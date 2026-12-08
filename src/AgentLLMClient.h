//---------------------------------------------------------------------------
#ifndef AgentLLMClientH
#define AgentLLMClientH
//---------------------------------------------------------------------------
#include <System.Classes.hpp>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>
//---------------------------------------------------------------------------

struct TLLMToolCall
{
    System::UnicodeString Id;
    System::UnicodeString Type;
    System::UnicodeString FunctionName;
    System::UnicodeString ArgumentsJson;

    TLLMToolCall();
};

struct TLLMMessage
{
    System::UnicodeString Role;
    System::UnicodeString Content;
    System::UnicodeString ToolCallId;
    System::UnicodeString Name;
    std::vector<TLLMToolCall> ToolCalls;

    TLLMMessage();
};

struct TLLMToolDefinition
{
    System::UnicodeString Name;
    System::UnicodeString Description;
    System::UnicodeString ParametersSchemaJson;
};

struct TLLMRequest
{
    System::UnicodeString ServerUrl;
    System::UnicodeString ModelName;
    System::UnicodeString ApiKey;
    int TimeoutMs;
    double Temperature;
    bool Stream;
    System::UnicodeString ReasoningEffort;
    std::vector<TLLMMessage> Messages;
    std::vector<TLLMToolDefinition> Tools;

    TLLMRequest();
};

struct TLLMResponse
{
    bool Success;
    bool Cancelled;
    int HttpStatus;
    System::UnicodeString FinishReason;
    System::UnicodeString Content;
    System::UnicodeString ReasoningContent;
    std::vector<TLLMToolCall> ToolCalls;
    System::UnicodeString ErrorMessage;
    System::UnicodeString RawResponse;

    TLLMResponse();
};

struct TServerProbeResult
{
    bool HealthOk;
    bool ModelsOk;
    System::UnicodeString SummaryText;
    System::UnicodeString DetailText;
    std::vector<System::UnicodeString> Models;

    TServerProbeResult();
};

class TLLMCancelToken
{
private:
    std::shared_ptr<std::atomic<bool>> FFlag;

public:
    TLLMCancelToken();
    explicit TLLMCancelToken(std::shared_ptr<std::atomic<bool>> AFlag);

    static TLLMCancelToken Create();

    void Cancel();
    bool IsCancelled() const;
    std::shared_ptr<std::atomic<bool>> RawFlag() const;
};

struct TLLMCallbacks
{
    std::function<void(const System::UnicodeString& DeltaText)> OnTextDelta;
    std::function<void(const System::UnicodeString& DeltaReasoning)> OnReasoningDelta;
    std::function<void(const System::UnicodeString& ToolName, int ArgChars)> OnToolCallProgress;
    std::function<void(const std::vector<TLLMToolCall>& ToolCalls)> OnToolCalls;
    std::function<void(const TLLMResponse& Response)> OnCompleted;
    std::function<void(const System::UnicodeString& ErrorMessage)> OnError;
};

class TAgentLLMClient
{
private:
    TLLMCancelToken FActiveToken;

public:
    TAgentLLMClient();
    ~TAgentLLMClient();

    TLLMCancelToken SendChatCompletionAsync(
        const TLLMRequest& ARequest,
        const TLLMCallbacks& ACallbacks,
        const std::shared_ptr<std::atomic<bool>>& AAliveFlag = nullptr);

    void CancelActive();

    static System::UnicodeString __fastcall DeriveBaseApiUrl(const System::UnicodeString& AChatUrl);
    static TLLMCancelToken ProbeServerAsync(
        const System::UnicodeString& AServerUrl,
        const System::UnicodeString& AApiKey,
        const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
        const std::shared_ptr<std::atomic<bool>>& AAliveFlag,
        std::function<void(const TServerProbeResult&)> AOnCompleted);

    static System::UnicodeString __fastcall BuildRequestPayloadJson(const TLLMRequest& ARequest);
    static TLLMResponse __fastcall ParseNonStreamingResponse(int AHttpStatus,
                                                             const System::UnicodeString& AStatusText,
                                                             const System::UnicodeString& ABodyText);
    static std::vector<TLLMToolDefinition> __fastcall BuildAgentToolDefinitions(
        bool AReadOnlyMode = false,
        bool AEnableWebTools = true);
    static std::vector<TLLMToolCall> __fastcall ExtractToolCallsFromText(
        const System::UnicodeString& AText,
        const std::vector<TLLMToolDefinition>& AAllowedTools);
    static System::UnicodeString __fastcall StripMarkdownCodeFences(const System::UnicodeString& AText);
    static int __fastcall EstimateTokens(const System::UnicodeString& AText);
    static int __fastcall EstimateMessagesTokens(const std::vector<TLLMMessage>& AMessages);
};

//---------------------------------------------------------------------------
#endif
