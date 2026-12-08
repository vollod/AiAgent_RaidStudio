//---------------------------------------------------------------------------
#pragma hdrstop

#include "AgentLLMClient.h"
#include <System.Net.HttpClient.hpp>
#include <System.Net.URLClient.hpp>
#include <System.JSON.hpp>
#include <System.Threading.hpp>
#include <System.SysUtils.hpp>
#include <Winapi.Windows.hpp>
#include <algorithm>
#include <cstring>
#include <string>
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

namespace
{
    System::UnicodeString __fastcall Utf8BytesToUnicode(const char* AData, size_t ALength)
    {
        if (AData == nullptr || ALength == 0)
        {
            return L"";
        }

        size_t offset = 0;
        if (ALength >= 3 &&
            static_cast<unsigned char>(AData[0]) == 0xEF &&
            static_cast<unsigned char>(AData[1]) == 0xBB &&
            static_cast<unsigned char>(AData[2]) == 0xBF)
        {
            offset = 3;
        }

        const size_t payload = ALength - offset;
        if (payload == 0)
        {
            return L"";
        }

        System::DynamicArray<System::Byte> bytes;
        bytes.Length = static_cast<int>(payload);
        std::memcpy(&bytes[0], AData + offset, payload);
        return System::Sysutils::TEncoding::UTF8->GetString(bytes);
    }

    System::UnicodeString __fastcall GetJsonStringSafe(
        System::Json::TJSONObject* AObj,
        const System::UnicodeString& AKey)
    {
        if (AObj == nullptr)
        {
            return L"";
        }

        System::Json::TJSONValue* val = AObj->GetValue(AKey);
        if (val == nullptr || dynamic_cast<System::Json::TJSONNull*>(val) != nullptr)
        {
            return L"";
        }

        if (System::Json::TJSONString* strVal = dynamic_cast<System::Json::TJSONString*>(val))
        {
            return strVal->Value();
        }

        return val->Value();
    }

    int __fastcall GetJsonIntSafe(
        System::Json::TJSONObject* AObj,
        const System::UnicodeString& AKey,
        int AFallback)
    {
        if (AObj == nullptr)
        {
            return AFallback;
        }

        System::Json::TJSONValue* val = AObj->GetValue(AKey);
        if (val == nullptr || dynamic_cast<System::Json::TJSONNull*>(val) != nullptr)
        {
            return AFallback;
        }

        int parsed = AFallback;
        if (System::Sysutils::TryStrToInt(val->Value().Trim(), parsed))
        {
            return parsed;
        }

        return AFallback;
    }

    void __fastcall ParseToolCallsArray(
        System::Json::TJSONArray* AArr,
        std::vector<TLLMToolCall>& AOutCalls,
        bool AIsStreamingDelta)
    {
        if (AArr == nullptr)
        {
            return;
        }

        for (int i = 0; i < AArr->Count; ++i)
        {
            System::Json::TJSONObject* tcObj =
                dynamic_cast<System::Json::TJSONObject*>(AArr->Items[i]);
            if (tcObj == nullptr)
            {
                continue;
            }

            const int index = AIsStreamingDelta ? GetJsonIntSafe(tcObj, L"index", i) : i;
            if (index < 0)
            {
                continue;
            }

            const size_t targetIdx = static_cast<size_t>(index);
            if (targetIdx >= AOutCalls.size())
            {
                AOutCalls.resize(targetIdx + 1);
            }

            TLLMToolCall& target = AOutCalls[targetIdx];

            const System::UnicodeString idVal = GetJsonStringSafe(tcObj, L"id");
            if (!idVal.IsEmpty())
            {
                target.Id = idVal;
            }

            const System::UnicodeString typeVal = GetJsonStringSafe(tcObj, L"type");
            if (!typeVal.IsEmpty())
            {
                target.Type = typeVal;
            }
            else if (target.Type.IsEmpty())
            {
                target.Type = L"function";
            }

            if (System::Json::TJSONObject* fnObj =
                    dynamic_cast<System::Json::TJSONObject*>(tcObj->GetValue(L"function")))
            {
                const System::UnicodeString fnName = GetJsonStringSafe(fnObj, L"name");
                if (!fnName.IsEmpty())
                {
                    if (AIsStreamingDelta)
                    {
                        target.FunctionName += fnName;
                    }
                    else
                    {
                        target.FunctionName = fnName;
                    }
                }

                const System::UnicodeString fnArgs = GetJsonStringSafe(fnObj, L"arguments");
                if (!fnArgs.IsEmpty())
                {
                    if (AIsStreamingDelta)
                    {
                        target.ArgumentsJson += fnArgs;
                    }
                    else
                    {
                        target.ArgumentsJson = fnArgs;
                    }
                }
            }
        }
    }

    class THttpStreamBridge : public System::TObject
    {
    public:
        System::Classes::TMemoryStream* ResponseStream;
        std::shared_ptr<std::atomic<bool>> CancelFlag;
        std::shared_ptr<std::atomic<bool>> AliveFlag;
        TLLMCallbacks Callbacks;
        std::vector<TLLMToolCall> AccumulatedToolCalls;
        System::UnicodeString AccumulatedContent;
        System::UnicodeString AccumulatedReasoning;
        System::UnicodeString FinishReason;
        std::string SseLineBuffer;
        __int64 LastReadOffset;
        ULONGLONG LastToolProgressTick;
        bool SawSseData;
        bool SawDone;
        bool StreamMode;

        __fastcall THttpStreamBridge()
            : System::TObject()
            , ResponseStream(nullptr)
            , LastReadOffset(0)
            , LastToolProgressTick(0)
            , SawSseData(false)
            , SawDone(false)
            , StreamMode(false)
        {
        }

        void __fastcall HandleReceiveData(
            System::TObject* const /*Sender*/,
            __int64 /*AContentLength*/,
            __int64 /*AReadCount*/,
            bool& Abort)
        {
            if (CancelFlag && CancelFlag->load())
            {
                Abort = true;
                return;
            }

            if (StreamMode)
            {
                ConsumePendingBytes(false);
            }
        }

        void ConsumePendingBytes(bool AFlushPartialLine)
        {
            if (ResponseStream == nullptr)
            {
                return;
            }

            const __int64 totalSize = ResponseStream->Size;
            if (totalSize > LastReadOffset && ResponseStream->Memory != nullptr)
            {
                const char* basePtr = static_cast<const char*>(ResponseStream->Memory);
                const size_t deltaLen = static_cast<size_t>(totalSize - LastReadOffset);
                SseLineBuffer.append(basePtr + LastReadOffset, deltaLen);
                LastReadOffset = totalSize;
            }

            while (true)
            {
                const size_t nlPos = SseLineBuffer.find('\n');
                if (nlPos == std::string::npos)
                {
                    break;
                }

                std::string rawLine = SseLineBuffer.substr(0, nlPos);
                SseLineBuffer.erase(0, nlPos + 1);
                if (!rawLine.empty() && rawLine.back() == '\r')
                {
                    rawLine.pop_back();
                }

                ProcessSseLine(rawLine);
            }

            if (AFlushPartialLine && !SseLineBuffer.empty())
            {
                std::string tail = SseLineBuffer;
                SseLineBuffer.clear();
                if (!tail.empty() && tail.back() == '\r')
                {
                    tail.pop_back();
                }
                ProcessSseLine(tail);
            }
        }

        void ProcessSseLine(const std::string& ARawLine)
        {
            if (ARawLine.empty())
            {
                return;
            }

            const std::string prefix = "data:";
            if (ARawLine.compare(0, prefix.size(), prefix) != 0)
            {
                return;
            }

            std::string payload = ARawLine.substr(prefix.size());
            const size_t firstChar = payload.find_first_not_of(" \t");
            if (firstChar == std::string::npos)
            {
                return;
            }
            payload.erase(0, firstChar);

            if (payload == "[DONE]")
            {
                SawSseData = true;
                SawDone = true;
                return;
            }

            const System::UnicodeString jsonLine = Utf8BytesToUnicode(payload.data(), payload.size());
            std::unique_ptr<System::Json::TJSONValue> rootVal(
                System::Json::TJSONObject::ParseJSONValue(jsonLine));
            System::Json::TJSONObject* rootObj =
                dynamic_cast<System::Json::TJSONObject*>(rootVal.get());
            if (rootObj == nullptr)
            {
                return;
            }

            SawSseData = true;

            System::Json::TJSONArray* choices =
                dynamic_cast<System::Json::TJSONArray*>(rootObj->GetValue(L"choices"));
            if (choices == nullptr || choices->Count == 0)
            {
                return;
            }

            System::Json::TJSONObject* choice0 =
                dynamic_cast<System::Json::TJSONObject*>(choices->Items[0]);
            if (choice0 == nullptr)
            {
                return;
            }

            const System::UnicodeString finish = GetJsonStringSafe(choice0, L"finish_reason");
            if (!finish.IsEmpty())
            {
                FinishReason = finish;
            }

            System::Json::TJSONObject* deltaObj =
                dynamic_cast<System::Json::TJSONObject*>(choice0->GetValue(L"delta"));
            if (deltaObj == nullptr)
            {
                deltaObj = dynamic_cast<System::Json::TJSONObject*>(choice0->GetValue(L"message"));
            }
            if (deltaObj == nullptr)
            {
                return;
            }

            System::UnicodeString deltaReasoning = GetJsonStringSafe(deltaObj, L"reasoning_content");
            if (deltaReasoning.IsEmpty())
            {
                deltaReasoning = GetJsonStringSafe(deltaObj, L"reasoning");
            }
            if (!deltaReasoning.IsEmpty())
            {
                AccumulatedReasoning += deltaReasoning;

                if (Callbacks.OnReasoningDelta)
                {
                    auto rcb = Callbacks.OnReasoningDelta;
                    auto alive = AliveFlag;
                    auto cancel = CancelFlag;
                    System::UnicodeString copyReasoning = deltaReasoning;

                    System::Classes::TThread::Queue(
                        nullptr,
                        [alive, cancel, rcb, copyReasoning]() {
                            if (alive && !alive->load()) return;
                            if (cancel && cancel->load()) return;
                            rcb(copyReasoning);
                        });
                }
            }

            const System::UnicodeString deltaText = GetJsonStringSafe(deltaObj, L"content");
            if (!deltaText.IsEmpty())
            {
                AccumulatedContent += deltaText;

                if (Callbacks.OnTextDelta)
                {
                    auto cb = Callbacks.OnTextDelta;
                    auto alive = AliveFlag;
                    auto cancel = CancelFlag;
                    System::UnicodeString copyDelta = deltaText;

                    System::Classes::TThread::Queue(
                        nullptr,
                        [alive, cancel, cb, copyDelta]() {
                            if (alive && !alive->load()) return;
                            if (cancel && cancel->load()) return;
                            cb(copyDelta);
                        });
                }
            }

            if (System::Json::TJSONArray* tcArr =
                    dynamic_cast<System::Json::TJSONArray*>(deltaObj->GetValue(L"tool_calls")))
            {
                ParseToolCallsArray(tcArr, AccumulatedToolCalls, true);

                if (Callbacks.OnToolCallProgress && !AccumulatedToolCalls.empty())
                {
                    const ULONGLONG nowTick = GetTickCount64();
                    if (LastToolProgressTick == 0 || (nowTick - LastToolProgressTick) >= 350)
                    {
                        LastToolProgressTick = nowTick;
                        System::UnicodeString activeTool;
                        int totalArgChars = 0;
                        for (const TLLMToolCall& tc : AccumulatedToolCalls)
                        {
                            if (!tc.FunctionName.IsEmpty())
                            {
                                activeTool = tc.FunctionName;
                            }
                            totalArgChars += tc.ArgumentsJson.Length();
                        }
                        if (activeTool.IsEmpty())
                        {
                            activeTool = L"tool";
                        }

                        auto progCb = Callbacks.OnToolCallProgress;
                        auto alive = AliveFlag;
                        auto cancel = CancelFlag;
                        System::Classes::TThread::Queue(
                            nullptr,
                            [alive, cancel, progCb, activeTool, totalArgChars]() {
                                if (alive && !alive->load()) return;
                                if (cancel && cancel->load()) return;
                                progCb(activeTool, totalArgChars);
                            });
                    }
                }
            }
        }
    };
}
//---------------------------------------------------------------------------

TLLMToolCall::TLLMToolCall()
    : Type(L"function")
{
}
//---------------------------------------------------------------------------

TLLMMessage::TLLMMessage()
{
}
//---------------------------------------------------------------------------

TLLMRequest::TLLMRequest()
    : TimeoutMs(120000)
    , Temperature(0.2)
    , Stream(true)
{
}
//---------------------------------------------------------------------------

TLLMResponse::TLLMResponse()
    : Success(false)
    , Cancelled(false)
    , HttpStatus(0)
{
}
//---------------------------------------------------------------------------

TServerProbeResult::TServerProbeResult()
    : HealthOk(false)
    , ModelsOk(false)
{
}
//---------------------------------------------------------------------------

TLLMCancelToken::TLLMCancelToken()
{
}
//---------------------------------------------------------------------------

TLLMCancelToken::TLLMCancelToken(std::shared_ptr<std::atomic<bool>> AFlag)
    : FFlag(std::move(AFlag))
{
}
//---------------------------------------------------------------------------

TLLMCancelToken TLLMCancelToken::Create()
{
    return TLLMCancelToken(std::make_shared<std::atomic<bool>>(false));
}
//---------------------------------------------------------------------------

void TLLMCancelToken::Cancel()
{
    if (FFlag)
    {
        FFlag->store(true);
    }
}
//---------------------------------------------------------------------------

bool TLLMCancelToken::IsCancelled() const
{
    return FFlag && FFlag->load();
}
//---------------------------------------------------------------------------

std::shared_ptr<std::atomic<bool>> TLLMCancelToken::RawFlag() const
{
    return FFlag;
}
//---------------------------------------------------------------------------

TAgentLLMClient::TAgentLLMClient()
{
}
//---------------------------------------------------------------------------

TAgentLLMClient::~TAgentLLMClient()
{
    CancelActive();
}
//---------------------------------------------------------------------------

void TAgentLLMClient::CancelActive()
{
    FActiveToken.Cancel();
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TAgentLLMClient::BuildRequestPayloadJson(const TLLMRequest& ARequest)
{
    std::unique_ptr<System::Json::TJSONObject> rootObj(new System::Json::TJSONObject());

    rootObj->AddPair(L"model", ARequest.ModelName);
    rootObj->AddPair(L"temperature", new System::Json::TJSONNumber(ARequest.Temperature));
    rootObj->AddPair(L"stream", new System::Json::TJSONBool(ARequest.Stream));

    const System::UnicodeString effort =
        System::Sysutils::LowerCase(ARequest.ReasoningEffort.Trim());
    if (!effort.IsEmpty() && effort != L"auto")
    {
        rootObj->AddPair(L"reasoning_effort", effort);
    }

    System::Json::TJSONArray* messagesArr = new System::Json::TJSONArray();
    for (const TLLMMessage& msg : ARequest.Messages)
    {
        System::Json::TJSONObject* msgObj = new System::Json::TJSONObject();
        msgObj->AddPair(L"role", msg.Role);

        if (!msg.ToolCallId.IsEmpty())
        {
            msgObj->AddPair(L"tool_call_id", msg.ToolCallId);
        }
        if (!msg.Name.IsEmpty())
        {
            msgObj->AddPair(L"name", msg.Name);
        }

        if (msg.Role == L"assistant" && !msg.ToolCalls.empty())
        {
            if (msg.Content.IsEmpty())
            {
                msgObj->AddPair(L"content", new System::Json::TJSONNull());
            }
            else
            {
                msgObj->AddPair(L"content", msg.Content);
            }

            System::Json::TJSONArray* tcArr = new System::Json::TJSONArray();
            for (const TLLMToolCall& tc : msg.ToolCalls)
            {
                System::Json::TJSONObject* tcObj = new System::Json::TJSONObject();
                tcObj->AddPair(L"id", tc.Id);
                tcObj->AddPair(
                    L"type",
                    tc.Type.IsEmpty() ? System::UnicodeString(L"function") : tc.Type);

                System::Json::TJSONObject* fnObj = new System::Json::TJSONObject();
                fnObj->AddPair(L"name", tc.FunctionName);
                fnObj->AddPair(
                    L"arguments",
                    tc.ArgumentsJson.Trim().IsEmpty() ? System::UnicodeString(L"{}") : tc.ArgumentsJson);
                tcObj->AddPair(L"function", fnObj);

                tcArr->AddElement(tcObj);
            }
            msgObj->AddPair(L"tool_calls", tcArr);
        }
        else
        {
            msgObj->AddPair(L"content", msg.Content);
        }

        messagesArr->AddElement(msgObj);
    }
    rootObj->AddPair(L"messages", messagesArr);

    if (!ARequest.Tools.empty())
    {
        System::Json::TJSONArray* toolsArr = new System::Json::TJSONArray();
        for (const TLLMToolDefinition& tool : ARequest.Tools)
        {
            System::Json::TJSONObject* toolObj = new System::Json::TJSONObject();
            toolObj->AddPair(L"type", System::UnicodeString(L"function"));

            System::Json::TJSONObject* fnObj = new System::Json::TJSONObject();
            fnObj->AddPair(L"name", tool.Name);
            fnObj->AddPair(L"description", tool.Description);

            System::Json::TJSONValue* paramsVal =
                System::Json::TJSONObject::ParseJSONValue(tool.ParametersSchemaJson);
            if (dynamic_cast<System::Json::TJSONObject*>(paramsVal) != nullptr)
            {
                fnObj->AddPair(L"parameters", paramsVal);
            }
            else
            {
                delete paramsVal;
                System::Json::TJSONObject* emptySchema = new System::Json::TJSONObject();
                emptySchema->AddPair(L"type", System::UnicodeString(L"object"));
                emptySchema->AddPair(L"properties", new System::Json::TJSONObject());
                fnObj->AddPair(L"parameters", emptySchema);
            }

            toolObj->AddPair(L"function", fnObj);
            toolsArr->AddElement(toolObj);
        }

        rootObj->AddPair(L"tools", toolsArr);
        rootObj->AddPair(L"tool_choice", System::UnicodeString(L"auto"));
    }

    return rootObj->ToJSON();
}
//---------------------------------------------------------------------------

TLLMResponse __fastcall TAgentLLMClient::ParseNonStreamingResponse(
    int AHttpStatus,
    const System::UnicodeString& AStatusText,
    const System::UnicodeString& ABodyText)
{
    TLLMResponse resp;
    resp.HttpStatus = AHttpStatus;
    resp.RawResponse = ABodyText;

    std::unique_ptr<System::Json::TJSONValue> rootVal(
        System::Json::TJSONObject::ParseJSONValue(ABodyText));
    System::Json::TJSONObject* rootObj =
        dynamic_cast<System::Json::TJSONObject*>(rootVal.get());

    if (AHttpStatus < 200 || AHttpStatus >= 300)
    {
        resp.Success = false;
        System::UnicodeString apiErr;
        if (rootObj != nullptr)
        {
            if (System::Json::TJSONObject* errObj =
                    dynamic_cast<System::Json::TJSONObject*>(rootObj->GetValue(L"error")))
            {
                apiErr = GetJsonStringSafe(errObj, L"message");
            }
        }
        if (apiErr.IsEmpty())
        {
            apiErr = ABodyText.SubString(1, 400);
        }
        resp.ErrorMessage =
            L"HTTP " + System::Sysutils::IntToStr(AHttpStatus) + L" " + AStatusText +
            (apiErr.IsEmpty() ? System::UnicodeString() : (L": " + apiErr));
        return resp;
    }

    if (rootObj == nullptr)
    {
        resp.Success = false;
        resp.ErrorMessage = L"Invalid JSON response from server.";
        return resp;
    }

    System::Json::TJSONArray* choices =
        dynamic_cast<System::Json::TJSONArray*>(rootObj->GetValue(L"choices"));
    if (choices == nullptr || choices->Count == 0)
    {
        resp.Success = false;
        resp.ErrorMessage = L"Response JSON contains no choices.";
        return resp;
    }

    System::Json::TJSONObject* choice0 =
        dynamic_cast<System::Json::TJSONObject*>(choices->Items[0]);
    if (choice0 == nullptr)
    {
        resp.Success = false;
        resp.ErrorMessage = L"Invalid choice object in JSON response.";
        return resp;
    }

    resp.FinishReason = GetJsonStringSafe(choice0, L"finish_reason");

    if (System::Json::TJSONObject* msgObj =
            dynamic_cast<System::Json::TJSONObject*>(choice0->GetValue(L"message")))
    {
        resp.Content = GetJsonStringSafe(msgObj, L"content");
        resp.ReasoningContent = GetJsonStringSafe(msgObj, L"reasoning_content");
        if (resp.ReasoningContent.IsEmpty())
        {
            resp.ReasoningContent = GetJsonStringSafe(msgObj, L"reasoning");
        }

        if (System::Json::TJSONArray* tcArr =
                dynamic_cast<System::Json::TJSONArray*>(msgObj->GetValue(L"tool_calls")))
        {
            ParseToolCallsArray(tcArr, resp.ToolCalls, false);
        }
    }

    for (size_t i = 0; i < resp.ToolCalls.size(); ++i)
    {
        if (resp.ToolCalls[i].Id.IsEmpty())
        {
            resp.ToolCalls[i].Id = L"call_" + System::Sysutils::IntToStr(static_cast<int>(i));
        }
    }

    resp.Success = true;
    return resp;
}
//---------------------------------------------------------------------------

TLLMCancelToken TAgentLLMClient::SendChatCompletionAsync(
    const TLLMRequest& ARequest,
    const TLLMCallbacks& ACallbacks,
    const std::shared_ptr<std::atomic<bool>>& AAliveFlag)
{
    FActiveToken.Cancel();
    FActiveToken = TLLMCancelToken::Create();

    TLLMCancelToken token = FActiveToken;
    std::shared_ptr<std::atomic<bool>> cancelFlag = token.RawFlag();
    std::shared_ptr<std::atomic<bool>> aliveFlag = AAliveFlag;
    TLLMRequest reqCopy = ARequest;
    TLLMCallbacks cbCopy = ACallbacks;

    System::Threading::TTask::Run([reqCopy, cbCopy, cancelFlag, aliveFlag]() {
        TLLMResponse finalResp;

        try
        {
            if (cancelFlag && cancelFlag->load())
            {
                finalResp.Cancelled = true;
            }
            else
            {
                std::unique_ptr<System::Net::Httpclient::THTTPClient> httpClient(
                    System::Net::Httpclient::THTTPClient::Create());
                httpClient->ConnectionTimeout = 10000;
                httpClient->SendTimeout = 15000;
                httpClient->ResponseTimeout = (reqCopy.TimeoutMs >= 1000) ? reqCopy.TimeoutMs : 120000;

                const System::UnicodeString payloadJson = BuildRequestPayloadJson(reqCopy);
                const System::UTF8String payloadUtf8(payloadJson);

                std::unique_ptr<System::Classes::TMemoryStream> reqStream(new System::Classes::TMemoryStream());
                if (payloadUtf8.Length() > 0)
                {
                    reqStream->WriteBuffer(payloadUtf8.c_str(), payloadUtf8.Length());
                }
                reqStream->Position = 0;

                std::unique_ptr<System::Classes::TMemoryStream> respStream(new System::Classes::TMemoryStream());

                std::unique_ptr<THttpStreamBridge> bridge(new THttpStreamBridge());
                bridge->ResponseStream = respStream.get();
                bridge->CancelFlag = cancelFlag;
                bridge->AliveFlag = aliveFlag;
                bridge->Callbacks = cbCopy;
                bridge->StreamMode = reqCopy.Stream;

                httpClient->OnReceiveData = bridge->HandleReceiveData;

                System::Net::Urlclient::TNetHeaders headers;
                const bool hasApiKey = !reqCopy.ApiKey.Trim().IsEmpty();
                headers.Length = hasApiKey ? 3 : 2;
                headers[0] = System::Net::Urlclient::TNameValuePair(L"Content-Type", L"application/json");
                headers[1] = System::Net::Urlclient::TNameValuePair(
                    L"Accept", L"text/event-stream, application/json");
                if (hasApiKey)
                {
                    headers[2] = System::Net::Urlclient::TNameValuePair(
                        L"Authorization", L"Bearer " + reqCopy.ApiKey.Trim());
                }

                System::Net::Httpclient::_di_IHTTPResponse httpResp =
                    httpClient->Post(reqCopy.ServerUrl.Trim(), reqStream.get(), respStream.get(), headers);

                httpClient->OnReceiveData = nullptr;

                if (reqCopy.Stream)
                {
                    bridge->ConsumePendingBytes(true);
                }

                if (cancelFlag && cancelFlag->load())
                {
                    finalResp.Cancelled = true;
                }
                else if (!httpResp)
                {
                    finalResp.Success = false;
                    finalResp.ErrorMessage = L"No HTTP response object returned.";
                }
                else
                {
                    const int statusCode = httpResp->StatusCode;
                    const System::UnicodeString statusText = httpResp->StatusText;

                    System::UnicodeString fullBody;
                    if (respStream->Size > 0 && respStream->Memory != nullptr)
                    {
                        fullBody = Utf8BytesToUnicode(
                            static_cast<const char*>(respStream->Memory),
                            static_cast<size_t>(respStream->Size));
                    }

                    if (statusCode >= 200 && statusCode < 300 && bridge->SawSseData)
                    {
                        finalResp.Success = true;
                        finalResp.HttpStatus = statusCode;
                        finalResp.FinishReason = bridge->FinishReason;
                        finalResp.Content = bridge->AccumulatedContent;
                        finalResp.ReasoningContent = bridge->AccumulatedReasoning;
                        finalResp.ToolCalls = bridge->AccumulatedToolCalls;
                        finalResp.RawResponse = fullBody;

                        for (size_t i = 0; i < finalResp.ToolCalls.size(); ++i)
                        {
                            if (finalResp.ToolCalls[i].Id.IsEmpty())
                            {
                                finalResp.ToolCalls[i].Id =
                                    L"call_" + System::Sysutils::IntToStr(static_cast<int>(i));
                            }
                        }
                    }
                    else
                    {
                        finalResp = ParseNonStreamingResponse(statusCode, statusText, fullBody);
                    }

                    if (finalResp.Success && finalResp.ToolCalls.empty() && !reqCopy.Tools.empty())
                    {
                        finalResp.ToolCalls = ExtractToolCallsFromText(finalResp.Content, reqCopy.Tools);
                    }
                }
            }
        }
        catch (const System::Sysutils::Exception& ex)
        {
            if (cancelFlag && cancelFlag->load())
            {
                finalResp.Cancelled = true;
            }
            else
            {
                finalResp.Success = false;
                finalResp.ErrorMessage = ex.Message;
            }
        }
        catch (const std::exception& ex)
        {
            if (cancelFlag && cancelFlag->load())
            {
                finalResp.Cancelled = true;
            }
            else
            {
                finalResp.Success = false;
                finalResp.ErrorMessage = System::UnicodeString(ex.what());
            }
        }
        catch (...)
        {
            if (cancelFlag && cancelFlag->load())
            {
                finalResp.Cancelled = true;
            }
            else
            {
                finalResp.Success = false;
                finalResp.ErrorMessage = L"Unknown exception during LLM HTTP request.";
            }
        }

        if (!finalResp.Cancelled && finalResp.Success && !finalResp.ToolCalls.empty() && cbCopy.OnToolCalls)
        {
            auto tcCb = cbCopy.OnToolCalls;
            auto tcCopy = finalResp.ToolCalls;
            System::Classes::TThread::Queue(
                nullptr,
                [aliveFlag, cancelFlag, tcCb, tcCopy]() {
                    if (aliveFlag && !aliveFlag->load()) return;
                    if (cancelFlag && cancelFlag->load()) return;
                    tcCb(tcCopy);
                });
        }

        if (!finalResp.Cancelled && !finalResp.Success && cbCopy.OnError)
        {
            auto errCb = cbCopy.OnError;
            System::UnicodeString errCopy = finalResp.ErrorMessage;
            System::Classes::TThread::Queue(
                nullptr,
                [aliveFlag, cancelFlag, errCb, errCopy]() {
                    if (aliveFlag && !aliveFlag->load()) return;
                    if (cancelFlag && cancelFlag->load()) return;
                    errCb(errCopy);
                });
        }

        if (cbCopy.OnCompleted)
        {
            auto doneCb = cbCopy.OnCompleted;
            System::Classes::TThread::Queue(
                nullptr,
                [aliveFlag, doneCb, finalResp]() {
                    if (aliveFlag && !aliveFlag->load()) return;
                    doneCb(finalResp);
                });
        }
    });

    return token;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TAgentLLMClient::DeriveBaseApiUrl(
    const System::UnicodeString& AChatUrl)
{
    System::UnicodeString u = AChatUrl.Trim();
    while (!u.IsEmpty() && u[u.Length()] == L'/')
    {
        u.Delete(u.Length(), 1);
    }

    const std::wstring ws(u.c_str(), static_cast<size_t>(u.Length()));
    const std::wstring lower = System::Sysutils::LowerCase(u).c_str();

    const size_t v1Pos = lower.find(L"/v1/");
    if (v1Pos != std::wstring::npos)
    {
        return System::UnicodeString(ws.substr(0, v1Pos).c_str());
    }
    if (lower.size() >= 3 && lower.compare(lower.size() - 3, 3, L"/v1") == 0)
    {
        return System::UnicodeString(ws.substr(0, ws.size() - 3).c_str());
    }

    const size_t chatPos = lower.find(L"/chat/completions");
    if (chatPos != std::wstring::npos)
    {
        return System::UnicodeString(ws.substr(0, chatPos).c_str());
    }

    return u;
}
//---------------------------------------------------------------------------

TLLMCancelToken TAgentLLMClient::ProbeServerAsync(
    const System::UnicodeString& AServerUrl,
    const System::UnicodeString& AApiKey,
    const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
    const std::shared_ptr<std::atomic<bool>>& AAliveFlag,
    std::function<void(const TServerProbeResult&)> AOnCompleted)
{
    std::shared_ptr<std::atomic<bool>> cancelFlag =
        ACancelFlag ? ACancelFlag : std::make_shared<std::atomic<bool>>(false);
    TLLMCancelToken token(cancelFlag);
    std::shared_ptr<std::atomic<bool>> aliveFlag = AAliveFlag;
    const System::UnicodeString baseUrl = DeriveBaseApiUrl(AServerUrl);
    const System::UnicodeString apiKey = AApiKey.Trim();

    System::Threading::TTask::Run([baseUrl, apiKey, cancelFlag, aliveFlag, AOnCompleted]() {
        TServerProbeResult res;

        try
        {
            if (baseUrl.IsEmpty())
            {
                res.SummaryText = L"Invalid server URL";
                res.DetailText = L"Server URL cannot be empty.";
            }
            else
            {
                std::unique_ptr<System::Net::Httpclient::THTTPClient> httpClient(
                    System::Net::Httpclient::THTTPClient::Create());
                httpClient->ConnectionTimeout = 5000;
                httpClient->SendTimeout = 5000;
                httpClient->ResponseTimeout = 8000;

                System::Net::Urlclient::TNetHeaders headers;
                if (!apiKey.IsEmpty())
                {
                    headers.Length = 2;
                    headers[0] = System::Net::Urlclient::TNameValuePair(L"Accept", L"application/json");
                    headers[1] = System::Net::Urlclient::TNameValuePair(
                        L"Authorization", L"Bearer " + apiKey);
                }
                else
                {
                    headers.Length = 1;
                    headers[0] = System::Net::Urlclient::TNameValuePair(L"Accept", L"application/json");
                }

                const System::UnicodeString healthUrl = baseUrl + L"/health";
                System::UnicodeString healthInfo;
                try
                {
                    std::unique_ptr<System::Classes::TMemoryStream> hStream(
                        new System::Classes::TMemoryStream());
                    System::Net::Httpclient::_di_IHTTPResponse hResp =
                        httpClient->Get(healthUrl, hStream.get(), headers);
                    if (hResp && hResp->StatusCode >= 200 && hResp->StatusCode < 300)
                    {
                        res.HealthOk = true;
                        healthInfo = L"/health OK (" + System::Sysutils::IntToStr(hResp->StatusCode) + L")";
                    }
                    else if (hResp)
                    {
                        healthInfo = L"/health HTTP " + System::Sysutils::IntToStr(hResp->StatusCode);
                    }
                }
                catch (const System::Sysutils::Exception& ex)
                {
                    healthInfo = L"/health: " + ex.Message;
                }

                if (!(cancelFlag && cancelFlag->load()))
                {
                    const System::UnicodeString modelsUrl = baseUrl + L"/v1/models";
                    System::UnicodeString modelsInfo;
                    try
                    {
                        std::unique_ptr<System::Classes::TMemoryStream> mStream(
                            new System::Classes::TMemoryStream());
                        System::Net::Httpclient::_di_IHTTPResponse mResp =
                            httpClient->Get(modelsUrl, mStream.get(), headers);
                        if (mResp && mResp->StatusCode >= 200 && mResp->StatusCode < 300 &&
                            mStream->Size > 0 && mStream->Memory != nullptr)
                        {
                            const System::UnicodeString jsonBody = Utf8BytesToUnicode(
                                static_cast<const char*>(mStream->Memory),
                                static_cast<size_t>(mStream->Size));
                            std::unique_ptr<System::Json::TJSONValue> rootVal(
                                System::Json::TJSONObject::ParseJSONValue(jsonBody));

                            System::Json::TJSONArray* arr = nullptr;
                            if (System::Json::TJSONObject* rootObj =
                                    dynamic_cast<System::Json::TJSONObject*>(rootVal.get()))
                            {
                                arr = dynamic_cast<System::Json::TJSONArray*>(rootObj->GetValue(L"data"));
                                if (arr == nullptr)
                                {
                                    arr = dynamic_cast<System::Json::TJSONArray*>(
                                        rootObj->GetValue(L"models"));
                                }
                            }
                            else
                            {
                                arr = dynamic_cast<System::Json::TJSONArray*>(rootVal.get());
                            }

                            if (arr != nullptr)
                            {
                                res.ModelsOk = true;
                                for (int i = 0; i < arr->Count; ++i)
                                {
                                    System::UnicodeString modelId;
                                    if (System::Json::TJSONObject* itemObj =
                                            dynamic_cast<System::Json::TJSONObject*>(arr->Items[i]))
                                    {
                                        modelId = GetJsonStringSafe(itemObj, L"id");
                                        if (modelId.IsEmpty())
                                        {
                                            modelId = GetJsonStringSafe(itemObj, L"model");
                                        }
                                    }
                                    else if (System::Json::TJSONString* itemStr =
                                                 dynamic_cast<System::Json::TJSONString*>(arr->Items[i]))
                                    {
                                        modelId = itemStr->Value();
                                    }

                                    modelId = modelId.Trim();
                                    if (!modelId.IsEmpty())
                                    {
                                        res.Models.push_back(modelId);
                                    }
                                }
                            }
                            modelsInfo = L"/v1/models: " +
                                         System::Sysutils::IntToStr(static_cast<int>(res.Models.size())) +
                                         L" model(s)";
                        }
                        else if (mResp)
                        {
                            modelsInfo = L"/v1/models HTTP " + System::Sysutils::IntToStr(mResp->StatusCode);
                        }
                    }
                    catch (const System::Sysutils::Exception& ex)
                    {
                        modelsInfo = L"/v1/models: " + ex.Message;
                    }

                    if (res.ModelsOk)
                    {
                        res.SummaryText =
                            (res.HealthOk ? System::UnicodeString(L"OK · ")
                                          : System::UnicodeString(L"Models · ")) +
                            System::Sysutils::IntToStr(static_cast<int>(res.Models.size())) +
                            L" model(s)";
                    }
                    else if (res.HealthOk)
                    {
                        res.SummaryText = L"/health OK (no /v1/models)";
                    }
                    else
                    {
                        res.SummaryText = L"Offline / Unreachable";
                    }

                    res.DetailText = healthInfo + L" | " + modelsInfo;
                }
            }
        }
        catch (const System::Sysutils::Exception& ex)
        {
            res.SummaryText = L"Probe failed";
            res.DetailText = ex.Message;
        }
        catch (...)
        {
            res.SummaryText = L"Probe failed";
            res.DetailText = L"Unknown error probing server.";
        }

        if (cancelFlag && cancelFlag->load())
        {
            return;
        }

        if (AOnCompleted)
        {
            System::Classes::TThread::Queue(
                nullptr,
                [aliveFlag, cancelFlag, AOnCompleted, res]() {
                    if (aliveFlag && !aliveFlag->load()) return;
                    if (cancelFlag && cancelFlag->load()) return;
                    AOnCompleted(res);
                });
        }
    });

    return token;
}
//---------------------------------------------------------------------------

std::vector<TLLMToolDefinition> __fastcall TAgentLLMClient::BuildAgentToolDefinitions(
    bool AReadOnlyMode,
    bool AEnableWebTools)
{
    std::vector<TLLMToolDefinition> tools;

    {
        TLLMToolDefinition t;
        t.Name = L"get_project_files";
        t.Description = L"List all C++ (.cpp, .h/.hpp), Delphi (.pas, .dpr, .dpk, .inc), and read-only form (.dfm, .fmx) files in the active RAD Studio project, plus project_type (cppbuilder or delphi).";
        t.ParametersSchemaJson =
            L"{\"type\":\"object\",\"properties\":{},\"required\":[]}";
        tools.push_back(t);
    }

    {
        TLLMToolDefinition t;
        t.Name = L"search_in_files";
        t.Description = L"Search for a symbol, class, #include, uses unit, or text substring across all active project files (C++, Delphi, and read-only .dfm/.fmx forms, including unsaved editor buffers). Returns file:line matches.";
        t.ParametersSchemaJson =
            L"{\"type\":\"object\",\"properties\":{\"query\":{\"type\":\"string\",\"description\":\"Text or identifier to search for.\"},\"case_sensitive\":{\"type\":\"boolean\",\"description\":\"Optional case-sensitive match (default false).\"},\"file_filter\":{\"type\":\"string\",\"description\":\"Optional filename/extension filter such as .h, .pas, or Move.cpp.\"},\"max_results\":{\"type\":\"integer\",\"description\":\"Optional max matches (default 40).\"}},\"required\":[\"query\"]}";
        tools.push_back(t);
    }

    {
        TLLMToolDefinition t;
        t.Name = L"read_file";
        t.Description = L"Read a project file OR any local file by full path (supports UTF-8/ANSI .cpp/.h/.pas/.dpr/.inc, unsaved editor buffers, and read-only .dfm/.fmx converted to text). Optionally pass start_line and end_line (1-based).";
        t.ParametersSchemaJson =
            L"{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\",\"description\":\"Relative project path or full local path.\"},\"start_line\":{\"type\":\"integer\",\"description\":\"Optional 1-based start line.\"},\"end_line\":{\"type\":\"integer\",\"description\":\"Optional 1-based end line.\"}},\"required\":[\"path\"]}";
        tools.push_back(t);
    }

    {
        TLLMToolDefinition t;
        t.Name = L"list_external_dir";
        t.Description = L"List files and subdirectories in a local folder outside the active project (e.g. legacy Delphi project folder, cloned GitHub repo, third-party SDK, or RAD Studio include directory) so you can inspect them with read_file.";
        t.ParametersSchemaJson =
            L"{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\",\"description\":\"Full directory path on disk.\"},\"filter\":{\"type\":\"string\",\"description\":\"Optional filename/extension substring filter.\"},\"recursive\":{\"type\":\"boolean\",\"description\":\"Walk subdirectories up to depth 4 (default true).\"},\"max_results\":{\"type\":\"integer\",\"description\":\"Max entries to return (default 80).\"}},\"required\":[\"path\"]}";
        tools.push_back(t);
    }

    {
        TLLMToolDefinition t;
        t.Name = L"search_external_dir";
        t.Description = L"Grep for a symbol, class, procedure, or text across source/form files (.pas, .dpr, .dfm, .fmx, .cpp, .h, .hpp) inside a local folder outside the active project (ideal for migrating legacy Delphi projects to C++Builder).";
        t.ParametersSchemaJson =
            L"{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\",\"description\":\"Full directory path on disk.\"},\"query\":{\"type\":\"string\",\"description\":\"Text or identifier to search for.\"},\"case_sensitive\":{\"type\":\"boolean\",\"description\":\"Optional case-sensitive match (default false).\"},\"file_filter\":{\"type\":\"string\",\"description\":\"Optional filename/extension filter such as .pas, .dfm, or .cpp.\"},\"recursive\":{\"type\":\"boolean\",\"description\":\"Search subdirectories up to depth 5 (default true).\"},\"max_results\":{\"type\":\"integer\",\"description\":\"Optional max matches (default 40).\"}},\"required\":[\"path\",\"query\"]}";
        tools.push_back(t);
    }

    if (AEnableWebTools)
    {
        {
            TLLMToolDefinition t;
            t.Name = L"github_browse";
            t.Description = L"Inspect a GitHub repository directly by URL or owner/repo: list directories, search file paths via query, or read any file content with optional start_line/end_line.";
            t.ParametersSchemaJson =
                L"{\"type\":\"object\",\"properties\":{\"repo\":{\"type\":\"string\",\"description\":\"GitHub URL (https://github.com/owner/repo) or owner/repo.\"},\"path\":{\"type\":\"string\",\"description\":\"Optional subdirectory or file path inside the repo.\"},\"branch\":{\"type\":\"string\",\"description\":\"Optional branch/tag/commit.\"},\"query\":{\"type\":\"string\",\"description\":\"Optional path substring to search across the repository tree.\"},\"start_line\":{\"type\":\"integer\"},\"end_line\":{\"type\":\"integer\"}},\"required\":[\"repo\"]}";
            tools.push_back(t);
        }

        {
            TLLMToolDefinition t;
            t.Name = L"fetch_url";
            t.Description = L"Fetch a public http/https webpage, documentation page, or raw file (GitHub blob URLs are automatically converted to raw). HTML is cleaned to readable text.";
            t.ParametersSchemaJson =
                L"{\"type\":\"object\",\"properties\":{\"url\":{\"type\":\"string\",\"description\":\"Public http/https URL.\"},\"start_line\":{\"type\":\"integer\"},\"end_line\":{\"type\":\"integer\"},\"raw\":{\"type\":\"boolean\",\"description\":\"Set true to skip HTML-to-text cleanup.\"}},\"required\":[\"url\"]}";
            tools.push_back(t);
        }

        {
            TLLMToolDefinition t;
            t.Name = L"search_web";
            t.Description = L"Search the web (DuckDuckGo HTML) for C++Builder/Delphi/VCL documentation, GitHub repositories, WinAPI examples, or error messages. Returns titles, URLs, and snippets.";
            t.ParametersSchemaJson =
                L"{\"type\":\"object\",\"properties\":{\"query\":{\"type\":\"string\",\"description\":\"Search query.\"},\"max_results\":{\"type\":\"integer\",\"description\":\"Max results (default 8).\"}},\"required\":[\"query\"]}";
            tools.push_back(t);
        }
    }

    if (!AReadOnlyMode)
    {
        {
            TLLMToolDefinition t;
            t.Name = L"patch_file";
            t.Description = L"PREFERRED for edits: replace ONLY lines start_line..end_line (1-based inclusive) in a source/header file (.cpp/.h/.pas/.dpr) via undoable editor writer (requires user confirmation; .dfm/.fmx writes are blocked).";
            t.ParametersSchemaJson =
                L"{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"},\"start_line\":{\"type\":\"integer\"},\"end_line\":{\"type\":\"integer\"},\"content\":{\"type\":\"string\",\"description\":\"Replacement lines for start_line..end_line ONLY.\"}},\"required\":[\"path\",\"start_line\",\"end_line\",\"content\"]}";
            tools.push_back(t);
        }

        {
            TLLMToolDefinition t;
            t.Name = L"edit_file";
            t.Description = L"Replace the ENTIRE content of a small source file (<120 lines) via undoable editor writer (requires user confirmation; .dfm/.fmx writes are blocked). For larger files, use patch_file instead.";
            t.ParametersSchemaJson =
                L"{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"},\"content\":{\"type\":\"string\"}},\"required\":[\"path\",\"content\"]}";
            tools.push_back(t);
        }
    }

    {
        TLLMToolDefinition t;
        t.Name = L"compile_project";
        t.Description = L"Build the active C++Builder or Delphi project via MSBuild and return structured compiler/linker errors and warnings.";
        t.ParametersSchemaJson =
            L"{\"type\":\"object\",\"properties\":{},\"required\":[]}";
        tools.push_back(t);
    }

    return tools;
}
//---------------------------------------------------------------------------

namespace
{
    bool __fastcall IsAllowedToolName(
        const System::UnicodeString& ACandidate,
        const std::vector<TLLMToolDefinition>& AAllowedTools,
        System::UnicodeString& AOutCanonicalName)
    {
        const System::UnicodeString trimmed = ACandidate.Trim();
        if (trimmed.IsEmpty())
        {
            return false;
        }

        for (const TLLMToolDefinition& def : AAllowedTools)
        {
            if (System::Sysutils::SameText(trimmed, def.Name))
            {
                AOutCanonicalName = def.Name;
                return true;
            }
        }
        return false;
    }

    System::UnicodeString __fastcall SerializeToolArgsValue(System::Json::TJSONValue* AArgsVal)
    {
        if (AArgsVal == nullptr || dynamic_cast<System::Json::TJSONNull*>(AArgsVal) != nullptr)
        {
            return L"{}";
        }
        if (System::Json::TJSONObject* argsObj = dynamic_cast<System::Json::TJSONObject*>(AArgsVal))
        {
            const System::UnicodeString s = argsObj->ToJSON().Trim();
            return s.IsEmpty() ? System::UnicodeString(L"{}") : s;
        }
        if (System::Json::TJSONString* argsStr = dynamic_cast<System::Json::TJSONString*>(AArgsVal))
        {
            const System::UnicodeString s = argsStr->Value().Trim();
            return s.IsEmpty() ? System::UnicodeString(L"{}") : s;
        }
        const System::UnicodeString raw = AArgsVal->Value().Trim();
        return raw.IsEmpty() ? System::UnicodeString(L"{}") : raw;
    }

    void __fastcall CollectToolCallsFromJsonObject(
        System::Json::TJSONObject* AObj,
        const std::vector<TLLMToolDefinition>& AAllowedTools,
        std::vector<TLLMToolCall>& AOutCalls)
    {
        if (AObj == nullptr)
        {
            return;
        }

        if (System::Json::TJSONArray* tcArr =
                dynamic_cast<System::Json::TJSONArray*>(AObj->GetValue(L"tool_calls")))
        {
            std::vector<TLLMToolCall> nested;
            ParseToolCallsArray(tcArr, nested, false);
            for (TLLMToolCall& tc : nested)
            {
                System::UnicodeString canonical;
                if (IsAllowedToolName(tc.FunctionName, AAllowedTools, canonical))
                {
                    tc.FunctionName = canonical;
                    if (tc.Id.IsEmpty())
                    {
                        tc.Id = L"call_text_" +
                                System::Sysutils::IntToStr(static_cast<int>(AOutCalls.size()));
                    }
                    if (tc.ArgumentsJson.Trim().IsEmpty())
                    {
                        tc.ArgumentsJson = L"{}";
                    }
                    AOutCalls.push_back(tc);
                }
            }
            return;
        }

        if (System::Json::TJSONObject* innerTc =
                dynamic_cast<System::Json::TJSONObject*>(AObj->GetValue(L"tool_call")))
        {
            CollectToolCallsFromJsonObject(innerTc, AAllowedTools, AOutCalls);
            return;
        }

        System::UnicodeString rawName = GetJsonStringSafe(AObj, L"name");
        System::Json::TJSONValue* argsVal = AObj->GetValue(L"arguments");
        if (argsVal == nullptr) argsVal = AObj->GetValue(L"parameters");
        if (argsVal == nullptr) argsVal = AObj->GetValue(L"args");

        if (rawName.IsEmpty())
        {
            rawName = GetJsonStringSafe(AObj, L"tool");
        }
        if (rawName.IsEmpty())
        {
            if (System::Json::TJSONObject* fnObj =
                    dynamic_cast<System::Json::TJSONObject*>(AObj->GetValue(L"function")))
            {
                rawName = GetJsonStringSafe(fnObj, L"name");
                if (argsVal == nullptr) argsVal = fnObj->GetValue(L"arguments");
                if (argsVal == nullptr) argsVal = fnObj->GetValue(L"parameters");
            }
            else
            {
                rawName = GetJsonStringSafe(AObj, L"function");
            }
        }

        System::UnicodeString canonicalName;
        if (!IsAllowedToolName(rawName, AAllowedTools, canonicalName))
        {
            return;
        }

        TLLMToolCall call;
        call.Id = L"call_text_" + System::Sysutils::IntToStr(static_cast<int>(AOutCalls.size()));
        call.Type = L"function";
        call.FunctionName = canonicalName;
        call.ArgumentsJson = SerializeToolArgsValue(argsVal);

        // Если модель передала path/content/start_line/end_line на верхнем уровне без обёртки arguments
        if (argsVal == nullptr &&
            (AObj->GetValue(L"path") != nullptr ||
             AObj->GetValue(L"file_path") != nullptr ||
             AObj->GetValue(L"content") != nullptr ||
             AObj->GetValue(L"start_line") != nullptr))
        {
            std::unique_ptr<System::Json::TJSONObject> fallbackArgs(new System::Json::TJSONObject());
            const System::UnicodeString p1 = GetJsonStringSafe(AObj, L"path");
            const System::UnicodeString p2 = GetJsonStringSafe(AObj, L"file_path");
            if (!p1.IsEmpty())
            {
                fallbackArgs->AddPair(L"path", p1);
            }
            else if (!p2.IsEmpty())
            {
                fallbackArgs->AddPair(L"path", p2);
            }
            const int sLine = GetJsonIntSafe(AObj, L"start_line", 0);
            const int eLine = GetJsonIntSafe(AObj, L"end_line", 0);
            if (sLine > 0)
            {
                fallbackArgs->AddPair(L"start_line", new System::Json::TJSONNumber(sLine));
            }
            if (eLine > 0)
            {
                fallbackArgs->AddPair(L"end_line", new System::Json::TJSONNumber(eLine));
            }
            if (AObj->GetValue(L"content") != nullptr)
            {
                fallbackArgs->AddPair(L"content", GetJsonStringSafe(AObj, L"content"));
            }
            call.ArgumentsJson = fallbackArgs->ToJSON();
        }

        AOutCalls.push_back(call);
    }
}

std::vector<TLLMToolCall> __fastcall TAgentLLMClient::ExtractToolCallsFromText(
    const System::UnicodeString& AText,
    const std::vector<TLLMToolDefinition>& AAllowedTools)
{
    std::vector<TLLMToolCall> result;
    if (AText.IsEmpty() || AAllowedTools.empty())
    {
        return result;
    }

    // Исключаем содержимое блоков <think>...</think>, чтобы модель не вызывала инструменты из размышлений
    System::UnicodeString scanText;
    {
        const std::wstring raw(AText.c_str(), static_cast<size_t>(AText.Length()));
        const std::wstring lower = System::Sysutils::LowerCase(AText).c_str();
        std::wstring stripped;
        stripped.reserve(raw.size());
        size_t pos = 0;
        while (pos < raw.size())
        {
            const size_t openPos = lower.find(L"<think>", pos);
            if (openPos == std::wstring::npos)
            {
                stripped.append(raw, pos, raw.size() - pos);
                break;
            }
            stripped.append(raw, pos, openPos - pos);
            const size_t closePos = lower.find(L"</think>", openPos + 7);
            if (closePos == std::wstring::npos)
            {
                break;
            }
            pos = closePos + 8;
        }
        scanText = System::UnicodeString(stripped.c_str());
    }

    const int len = scanText.Length();
    bool inString = false;
    bool escaped = false;
    int braceDepth = 0;
    int objectStart = 0;

    for (int i = 1; i <= len; ++i)
    {
        const wchar_t ch = scanText[i];

        if (braceDepth == 0)
        {
            if (ch == L'{')
            {
                braceDepth = 1;
                objectStart = i;
                inString = false;
                escaped = false;
            }
            continue;
        }

        if (inString)
        {
            if (escaped)
            {
                escaped = false;
            }
            else if (ch == L'\\')
            {
                escaped = true;
            }
            else if (ch == L'"')
            {
                inString = false;
            }
            continue;
        }

        if (ch == L'"')
        {
            inString = true;
        }
        else if (ch == L'{')
        {
            ++braceDepth;
        }
        else if (ch == L'}')
        {
            --braceDepth;
            if (braceDepth == 0 && objectStart > 0)
            {
                const System::UnicodeString candidate =
                    scanText.SubString(objectStart, i - objectStart + 1);
                std::unique_ptr<System::Json::TJSONValue> parsed(
                    System::Json::TJSONObject::ParseJSONValue(candidate));
                if (System::Json::TJSONObject* obj =
                        dynamic_cast<System::Json::TJSONObject*>(parsed.get()))
                {
                    CollectToolCallsFromJsonObject(obj, AAllowedTools, result);
                }
                objectStart = 0;
            }
        }
    }

    return result;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TAgentLLMClient::StripMarkdownCodeFences(const System::UnicodeString& AText)
{
    System::UnicodeString trimmed = AText.Trim();

    if (trimmed.Length() >= 3 && trimmed.SubString(1, 3) == L"```")
    {
        const int firstNewLine = trimmed.Pos(L"\n");
        if (firstNewLine > 0)
        {
            trimmed.Delete(1, firstNewLine);
        }
        else
        {
            trimmed.Delete(1, 3);
        }

        trimmed = trimmed.Trim();
        if (trimmed.Length() >= 3 &&
            trimmed.SubString(trimmed.Length() - 2, 3) == L"```")
        {
            trimmed.Delete(trimmed.Length() - 2, 3);
        }
    }

    return trimmed.Trim();
}
//---------------------------------------------------------------------------

int __fastcall TAgentLLMClient::EstimateTokens(const System::UnicodeString& AText)
{
    const int len = AText.Length();
    if (len <= 0)
    {
        return 0;
    }
    return std::max(1, (len * 2 + 6) / 7);
}
//---------------------------------------------------------------------------

int __fastcall TAgentLLMClient::EstimateMessagesTokens(const std::vector<TLLMMessage>& AMessages)
{
    int total = 0;
    for (const TLLMMessage& msg : AMessages)
    {
        total += 6;
        total += EstimateTokens(msg.Content);
        for (const TLLMToolCall& tc : msg.ToolCalls)
        {
            total += 8 + EstimateTokens(tc.FunctionName) + EstimateTokens(tc.ArgumentsJson);
        }
    }
    return total;
}
//---------------------------------------------------------------------------
