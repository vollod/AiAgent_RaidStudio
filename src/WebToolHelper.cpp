//---------------------------------------------------------------------------
#pragma hdrstop

#include "WebToolHelper.h"
#include "EditorHelper.h"
#include <System.Net.HttpClient.hpp>
#include <System.Net.URLClient.hpp>
#include <System.JSON.hpp>
#include <System.Threading.hpp>
#include <System.IOUtils.hpp>
#include <System.SysUtils.hpp>
#include <Winapi.Windows.hpp>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

namespace
{
    constexpr __int64 kMaxHttpDownloadBytes = 1572864; // 1.5 MB guard

    System::UnicodeString __fastcall MakeErrorJson(const System::UnicodeString& AMessage)
    {
        std::unique_ptr<System::Json::TJSONObject> obj(new System::Json::TJSONObject());
        obj->AddPair(L"error", AMessage);
        return obj->ToJSON();
    }

    System::UnicodeString __fastcall GetJsonStringSafe(
        System::Json::TJSONObject* AObj,
        const System::UnicodeString& AKey,
        bool* AOutFound = nullptr)
    {
        if (AOutFound != nullptr)
        {
            *AOutFound = false;
        }
        if (AObj == nullptr)
        {
            return L"";
        }

        System::Json::TJSONValue* val = AObj->GetValue(AKey);
        if (val == nullptr || dynamic_cast<System::Json::TJSONNull*>(val) != nullptr)
        {
            return L"";
        }

        if (AOutFound != nullptr)
        {
            *AOutFound = true;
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

    bool __fastcall GetJsonBoolSafe(
        System::Json::TJSONObject* AObj,
        const System::UnicodeString& AKey,
        bool AFallback)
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
        if (System::Json::TJSONBool* boolVal = dynamic_cast<System::Json::TJSONBool*>(val))
        {
            return boolVal->AsBoolean;
        }
        const System::UnicodeString lower = System::Sysutils::LowerCase(val->Value().Trim());
        if (lower == L"true" || lower == L"1") return true;
        if (lower == L"false" || lower == L"0") return false;
        return AFallback;
    }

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

    int __fastcall Base64CharValue(wchar_t ACh)
    {
        if (ACh >= L'A' && ACh <= L'Z') return static_cast<int>(ACh - L'A');
        if (ACh >= L'a' && ACh <= L'z') return static_cast<int>(ACh - L'a') + 26;
        if (ACh >= L'0' && ACh <= L'9') return static_cast<int>(ACh - L'0') + 52;
        if (ACh == L'+') return 62;
        if (ACh == L'/') return 63;
        return -1;
    }

    System::UnicodeString __fastcall DecodeBase64Utf8(const System::UnicodeString& ABase64)
    {
        std::string rawBytes;
        rawBytes.reserve(static_cast<size_t>((ABase64.Length() * 3) / 4));

        int val = 0;
        int bits = -8;
        const int len = ABase64.Length();
        for (int i = 1; i <= len; ++i)
        {
            const wchar_t ch = ABase64[i];
            if (ch == L'=')
            {
                break;
            }
            const int d = Base64CharValue(ch);
            if (d < 0)
            {
                continue;
            }
            val = (val << 6) + d;
            bits += 6;
            if (bits >= 0)
            {
                rawBytes.push_back(static_cast<char>((val >> bits) & 0xFF));
                bits -= 8;
            }
        }

        if (rawBytes.empty())
        {
            return L"";
        }
        return Utf8BytesToUnicode(rawBytes.data(), rawBytes.size());
    }

    System::UnicodeString __fastcall UrlEncodeUtf8(const System::UnicodeString& AText, bool ASpaceAsPlus)
    {
        const System::UTF8String utf8(AText);
        std::wstring encoded;
        const int len = utf8.Length();
        static const wchar_t kHex[] = L"0123456789ABCDEF";
        for (int i = 1; i <= len; ++i)
        {
            const unsigned char ch = static_cast<unsigned char>(utf8[i]);
            if ((ch >= 'A' && ch <= 'Z') ||
                (ch >= 'a' && ch <= 'z') ||
                (ch >= '0' && ch <= '9') ||
                ch == '-' || ch == '_' || ch == '.' || ch == '~')
            {
                encoded.push_back(static_cast<wchar_t>(ch));
            }
            else if (ch == ' ' && ASpaceAsPlus)
            {
                encoded.push_back(L'+');
            }
            else
            {
                encoded.push_back(L'%');
                encoded.push_back(kHex[(ch >> 4) & 0x0F]);
                encoded.push_back(kHex[ch & 0x0F]);
            }
        }
        return System::UnicodeString(encoded.c_str());
    }

    int __fastcall HexDigitVal(char ACh)
    {
        if (ACh >= '0' && ACh <= '9') return ACh - '0';
        if (ACh >= 'A' && ACh <= 'F') return (ACh - 'A') + 10;
        if (ACh >= 'a' && ACh <= 'f') return (ACh - 'a') + 10;
        return -1;
    }

    System::UnicodeString __fastcall UrlDecodeUtf8(const std::string& AEncoded)
    {
        std::string raw;
        raw.reserve(AEncoded.size());
        for (size_t i = 0; i < AEncoded.size(); ++i)
        {
            const char ch = AEncoded[i];
            if (ch == '+')
            {
                raw.push_back(' ');
            }
            else if (ch == '%' && (i + 2) < AEncoded.size())
            {
                const int hi = HexDigitVal(AEncoded[i + 1]);
                const int lo = HexDigitVal(AEncoded[i + 2]);
                if (hi >= 0 && lo >= 0)
                {
                    raw.push_back(static_cast<char>((hi << 4) | lo));
                    i += 2;
                    continue;
                }
                raw.push_back(ch);
            }
            else
            {
                raw.push_back(ch);
            }
        }
        return Utf8BytesToUnicode(raw.data(), raw.size());
    }

    bool __fastcall ParseHttpUrl(
        const System::UnicodeString& AUrl,
        std::wstring& AOutSchemeLower,
        std::wstring& AOutHostLower,
        std::wstring& AOutPath)
    {
        const System::UnicodeString trimmed = AUrl.Trim();
        const std::wstring w(trimmed.c_str(), static_cast<size_t>(trimmed.Length()));
        const size_t schemePos = w.find(L"://");
        if (schemePos == std::wstring::npos || schemePos == 0)
        {
            return false;
        }

        std::wstring scheme = w.substr(0, schemePos);
        for (wchar_t& c : scheme) c = static_cast<wchar_t>(std::towlower(c));
        if (scheme != L"http" && scheme != L"https")
        {
            return false;
        }

        const size_t authStart = schemePos + 3;
        size_t pathStart = w.find_first_of(L"/?#", authStart);
        std::wstring authority =
            (pathStart == std::wstring::npos)
                ? w.substr(authStart)
                : w.substr(authStart, pathStart - authStart);

        if (authority.empty() || authority.find(L'@') != std::wstring::npos)
        {
            return false;
        }

        std::wstring host = authority;
        if (host.front() == L'[')
        {
            const size_t closeBr = host.find(L']');
            if (closeBr == std::wstring::npos)
            {
                return false;
            }
            host = host.substr(1, closeBr - 1);
        }
        else
        {
            const size_t colonPos = host.find(L':');
            if (colonPos != std::wstring::npos)
            {
                host = host.substr(0, colonPos);
            }
        }

        for (wchar_t& c : host) c = static_cast<wchar_t>(std::towlower(c));
        if (host.empty())
        {
            return false;
        }

        AOutSchemeLower = scheme;
        AOutHostLower = host;
        AOutPath = (pathStart == std::wstring::npos) ? L"/" : w.substr(pathStart);
        return true;
    }

    bool __fastcall TryParseIPv4(const std::wstring& AHost, unsigned int& AOutIp)
    {
        int octets[4] = {0, 0, 0, 0};
        int idx = 0;
        int cur = 0;
        bool hasDigit = false;

        for (size_t i = 0; i < AHost.size(); ++i)
        {
            const wchar_t ch = AHost[i];
            if (ch >= L'0' && ch <= L'9')
            {
                cur = cur * 10 + static_cast<int>(ch - L'0');
                if (cur > 255) return false;
                hasDigit = true;
            }
            else if (ch == L'.')
            {
                if (!hasDigit || idx >= 3) return false;
                octets[idx++] = cur;
                cur = 0;
                hasDigit = false;
            }
            else
            {
                return false;
            }
        }
        if (!hasDigit || idx != 3) return false;
        octets[3] = cur;

        AOutIp =
            (static_cast<unsigned int>(octets[0]) << 24) |
            (static_cast<unsigned int>(octets[1]) << 16) |
            (static_cast<unsigned int>(octets[2]) << 8) |
            static_cast<unsigned int>(octets[3]);
        return true;
    }

    bool __fastcall IsAllowedPublicHttpUrl(
        const System::UnicodeString& AUrl,
        System::UnicodeString& AOutReason)
    {
        std::wstring scheme;
        std::wstring host;
        std::wstring path;
        if (!ParseHttpUrl(AUrl, scheme, host, path))
        {
            AOutReason = L"Only public http:// or https:// URLs without embedded credentials are allowed.";
            return false;
        }

        if (host == L"localhost" ||
            host == L"::1" ||
            host == L"0:0:0:0:0:0:0:1" ||
            (host.size() >= 6 && host.compare(host.size() - 6, 6, L".local") == 0) ||
            (host.size() >= 10 && host.compare(host.size() - 10, 10, L".localhost") == 0))
        {
            AOutReason = L"Blocked local/loopback host for security: " + System::UnicodeString(host.c_str());
            return false;
        }

        if (host.find(L':') != std::wstring::npos)
        {
            if (host.compare(0, 4, L"fe80") == 0 ||
                host.compare(0, 2, L"fc") == 0 ||
                host.compare(0, 2, L"fd") == 0)
            {
                AOutReason = L"Blocked link-local/private IPv6 host: " + System::UnicodeString(host.c_str());
                return false;
            }
        }

        unsigned int ip = 0;
        if (TryParseIPv4(host, ip))
        {
            const unsigned int b0 = (ip >> 24) & 0xFF;
            const unsigned int b1 = (ip >> 16) & 0xFF;
            if (b0 == 0 ||
                b0 == 10 ||
                b0 == 127 ||
                (b0 == 169 && b1 == 254) ||
                (b0 == 172 && b1 >= 16 && b1 <= 31) ||
                (b0 == 192 && b1 == 168))
            {
                AOutReason = L"Blocked private/loopback IPv4 address: " + System::UnicodeString(host.c_str());
                return false;
            }
        }

        return true;
    }

    System::UnicodeString __fastcall NormalizeGitHubBlobUrl(
        const System::UnicodeString& AUrl,
        bool& AOutConverted)
    {
        AOutConverted = false;
        std::wstring scheme;
        std::wstring host;
        std::wstring path;
        if (!ParseHttpUrl(AUrl, scheme, host, path) || host != L"github.com")
        {
            return AUrl.Trim();
        }

        // /owner/repo/blob/branch/file... -> https://raw.githubusercontent.com/owner/repo/branch/file...
        const size_t blobPos = path.find(L"/blob/");
        if (blobPos == std::wstring::npos || blobPos <= 1)
        {
            return AUrl.Trim();
        }

        const std::wstring prefix = path.substr(0, blobPos); // /owner/repo
        const size_t secondSlash = prefix.find(L'/', 1);
        if (secondSlash == std::wstring::npos || prefix.find(L'/', secondSlash + 1) != std::wstring::npos)
        {
            return AUrl.Trim();
        }

        std::wstring rest = path.substr(blobPos + 6); // branch/file...
        const size_t qPos = rest.find_first_of(L"?#");
        if (qPos != std::wstring::npos)
        {
            rest = rest.substr(0, qPos);
        }
        if (rest.empty())
        {
            return AUrl.Trim();
        }

        AOutConverted = true;
        return L"https://raw.githubusercontent.com" +
               System::UnicodeString(prefix.c_str()) + L"/" +
               System::UnicodeString(rest.c_str());
    }

    size_t __fastcall FindLowerSubstring(
        const std::wstring& AHaystackLower,
        const std::wstring& ANeedleLower,
        size_t AFromPos)
    {
        return AHaystackLower.find(ANeedleLower, AFromPos);
    }

    std::wstring __fastcall DecodeHtmlEntitiesW(const std::wstring& AText)
    {
        std::wstring out;
        out.reserve(AText.size());

        for (size_t i = 0; i < AText.size(); ++i)
        {
            if (AText[i] == L'&')
            {
                const size_t semi = AText.find(L';', i + 1);
                if (semi != std::wstring::npos && (semi - i) <= 10)
                {
                    const std::wstring ent = AText.substr(i + 1, semi - i - 1);
                    std::wstring entLower = ent;
                    for (wchar_t& c : entLower) c = static_cast<wchar_t>(std::towlower(c));

                    if (entLower == L"amp") { out.push_back(L'&'); i = semi; continue; }
                    if (entLower == L"lt") { out.push_back(L'<'); i = semi; continue; }
                    if (entLower == L"gt") { out.push_back(L'>'); i = semi; continue; }
                    if (entLower == L"quot") { out.push_back(L'"'); i = semi; continue; }
                    if (entLower == L"apos" || entLower == L"#39") { out.push_back(L'\''); i = semi; continue; }
                    if (entLower == L"nbsp") { out.push_back(L' '); i = semi; continue; }
                    if (entLower == L"mdash") { out.push_back(L'-'); out.push_back(L'-'); i = semi; continue; }
                    if (entLower == L"ndash") { out.push_back(L'-'); i = semi; continue; }

                    if (ent.size() >= 2 && ent[0] == L'#')
                    {
                        unsigned long code = 0;
                        bool ok = false;
                        if (ent.size() >= 3 && (ent[1] == L'x' || ent[1] == L'X'))
                        {
                            wchar_t* endPtr = nullptr;
                            code = std::wcstoul(ent.c_str() + 2, &endPtr, 16);
                            ok = (endPtr != nullptr && *endPtr == 0 && code > 0 && code < 0x10000);
                        }
                        else
                        {
                            wchar_t* endPtr = nullptr;
                            code = std::wcstoul(ent.c_str() + 1, &endPtr, 10);
                            ok = (endPtr != nullptr && *endPtr == 0 && code > 0 && code < 0x10000);
                        }
                        if (ok)
                        {
                            out.push_back(static_cast<wchar_t>(code));
                            i = semi;
                            continue;
                        }
                    }
                }
            }
            out.push_back(AText[i]);
        }
        return out;
    }

    bool __fastcall LooksLikeHtmlBody(const System::UnicodeString& AUrl, const System::UnicodeString& ABody)
    {
        const System::UnicodeString lowerUrl = System::Sysutils::LowerCase(AUrl);
        if (lowerUrl.Pos(L"raw.githubusercontent.com") > 0 ||
            lowerUrl.Pos(L".json") > 0 ||
            lowerUrl.Pos(L".cpp") > 0 ||
            lowerUrl.Pos(L".hpp") > 0 ||
            lowerUrl.Pos(L".h") > 0 ||
            lowerUrl.Pos(L".txt") > 0 ||
            lowerUrl.Pos(L".md") > 0)
        {
            return false;
        }

        const System::UnicodeString sample =
            System::Sysutils::LowerCase(ABody.TrimLeft().SubString(1, 512));
        return sample.Pos(L"<!doctype html") > 0 ||
               sample.Pos(L"<html") > 0 ||
               sample.Pos(L"<head") > 0 ||
               sample.Pos(L"<body") > 0;
    }

    System::UnicodeString __fastcall StripHtmlToReadableText(const System::UnicodeString& AHtml)
    {
        const std::wstring raw(AHtml.c_str(), static_cast<size_t>(AHtml.Length()));
        std::wstring lower = raw;
        for (wchar_t& c : lower) c = static_cast<wchar_t>(std::towlower(c));

        std::wstring text;
        text.reserve(raw.size() / 2);

        size_t i = 0;
        while (i < raw.size())
        {
            if (raw[i] == L'<')
            {
                if (lower.compare(i, 4, L"<!--") == 0)
                {
                    const size_t endCom = lower.find(L"-->", i + 4);
                    i = (endCom == std::wstring::npos) ? raw.size() : (endCom + 3);
                    continue;
                }

                auto skipBlockTag = [&](const wchar_t* AOpenTag, size_t AOpenLen,
                                        const wchar_t* ACloseTag, size_t ACloseLen) -> bool {
                    if (lower.compare(i, AOpenLen, AOpenTag) == 0 &&
                        (i + AOpenLen >= lower.size() ||
                         lower[i + AOpenLen] == L'>' ||
                         std::iswspace(lower[i + AOpenLen]) != 0))
                    {
                        const size_t endTag = FindLowerSubstring(lower, ACloseTag, i + AOpenLen);
                        i = (endTag == std::wstring::npos) ? raw.size() : (endTag + ACloseLen);
                        return true;
                    }
                    return false;
                };

                if (skipBlockTag(L"<script", 7, L"</script>", 9) ||
                    skipBlockTag(L"<style", 6, L"</style>", 8) ||
                    skipBlockTag(L"<noscript", 9, L"</noscript>", 11) ||
                    skipBlockTag(L"<svg", 4, L"</svg>", 6))
                {
                    continue;
                }

                const size_t gt = raw.find(L'>', i + 1);
                if (gt == std::wstring::npos)
                {
                    break;
                }

                const std::wstring tagInner = lower.substr(i + 1, gt - i - 1);
                std::wstring tagName;
                size_t k = 0;
                while (k < tagInner.size() && (tagInner[k] == L'/' || std::iswspace(tagInner[k]) != 0))
                {
                    ++k;
                }
                while (k < tagInner.size() && std::iswalnum(tagInner[k]) != 0)
                {
                    tagName.push_back(tagInner[k]);
                    ++k;
                }

                if (tagName == L"br" || tagName == L"p" || tagName == L"div" ||
                    tagName == L"li" || tagName == L"tr" || tagName == L"pre" ||
                    tagName == L"blockquote" || tagName == L"section" || tagName == L"article" ||
                    (tagName.size() == 2 && tagName[0] == L'h' && tagName[1] >= L'1' && tagName[1] <= L'6'))
                {
                    if (text.empty() || text.back() != L'\n')
                    {
                        text.push_back(L'\n');
                    }
                }
                else if (tagName == L"td" || tagName == L"th")
                {
                    if (!text.empty() && text.back() != L' ' && text.back() != L'\n')
                    {
                        text.push_back(L' ');
                    }
                }

                i = gt + 1;
                continue;
            }

            text.push_back(raw[i]);
            ++i;
        }

        const std::wstring decoded = DecodeHtmlEntitiesW(text);
        std::wstring cleaned;
        cleaned.reserve(decoded.size());

        int blankRun = 0;
        bool lineHasText = false;
        bool prevSpace = false;
        for (wchar_t ch : decoded)
        {
            if (ch == L'\r')
            {
                continue;
            }
            if (ch == L'\n')
            {
                if (lineHasText)
                {
                    cleaned.push_back(L'\r');
                    cleaned.push_back(L'\n');
                    lineHasText = false;
                    blankRun = 0;
                }
                else if (blankRun < 1)
                {
                    cleaned.push_back(L'\r');
                    cleaned.push_back(L'\n');
                    ++blankRun;
                }
                prevSpace = false;
                continue;
            }
            if (ch == L' ' || ch == L'\t')
            {
                if (lineHasText && !prevSpace)
                {
                    cleaned.push_back(L' ');
                    prevSpace = true;
                }
                continue;
            }

            cleaned.push_back(ch);
            lineHasText = true;
            prevSpace = false;
        }

        return System::UnicodeString(cleaned.c_str()).Trim();
    }

    System::UnicodeString __fastcall SliceLinesAndCap(
        const System::UnicodeString& AText,
        int AReqStart,
        int AReqEnd,
        int AMaxChars,
        int& AOutTotalLines,
        int& AOutStartLine,
        int& AOutEndLine,
        bool& AOutTruncated)
    {
        std::unique_ptr<System::Classes::TStringList> lines(new System::Classes::TStringList());
        lines->Text = AText;
        AOutTotalLines = std::max(1, lines->Count);
        AOutStartLine = 1;
        AOutEndLine = AOutTotalLines;
        AOutTruncated = false;

        System::UnicodeString output = AText;
        if (AReqStart > 0 && lines->Count > 0)
        {
            AOutStartLine = std::max(1, std::min(AReqStart, AOutTotalLines));
            AOutEndLine = (AReqEnd >= AOutStartLine)
                ? std::min(AReqEnd, AOutTotalLines)
                : std::min(AOutTotalLines, AOutStartLine + 149);

            System::UnicodeString slice;
            for (int ln = AOutStartLine; ln <= AOutEndLine && (ln - 1) < lines->Count; ++ln)
            {
                if (!slice.IsEmpty())
                {
                    slice += L"\r\n";
                }
                slice += lines->Strings[ln - 1];
            }
            output = slice;
        }

        if (output.Length() > AMaxChars)
        {
            output = output.SubString(1, AMaxChars) +
                     L"\r\n... [truncated at " + System::Sysutils::IntToStr(AMaxChars) + L" chars]";
            AOutTruncated = true;
        }
        return output;
    }

    class THttpWebAbortBridge : public System::TObject
    {
    public:
        std::shared_ptr<std::atomic<bool>> CancelFlag;
        __int64 MaxBytes;

        __fastcall THttpWebAbortBridge()
            : System::TObject()
            , MaxBytes(kMaxHttpDownloadBytes)
        {
        }

        void __fastcall HandleReceiveData(
            System::TObject* const /*Sender*/,
            __int64 /*AContentLength*/,
            __int64 AReadCount,
            bool& Abort)
        {
            if ((CancelFlag && CancelFlag->load()) || (MaxBytes > 0 && AReadCount > MaxBytes))
            {
                Abort = true;
            }
        }
    };

    bool __fastcall ExecuteHttpGet(
        const System::UnicodeString& AUrl,
        const System::Net::Urlclient::TNetHeaders& AHeaders,
        int ATimeoutMs,
        const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
        int& AOutStatusCode,
        System::UnicodeString& AOutStatusText,
        System::UnicodeString& AOutBody,
        System::UnicodeString& AOutError)
    {
        AOutStatusCode = 0;
        AOutStatusText = L"";
        AOutBody = L"";
        AOutError = L"";

        try
        {
            std::unique_ptr<System::Net::Httpclient::THTTPClient> httpClient(
                System::Net::Httpclient::THTTPClient::Create());
            httpClient->ConnectionTimeout = 10000;
            httpClient->SendTimeout = 10000;
            httpClient->ResponseTimeout = (ATimeoutMs >= 1000) ? ATimeoutMs : 20000;
            httpClient->UserAgent = L"CppAgentPlugin/1.0 (Win64 RAD Studio 13.2)";

            std::unique_ptr<System::Classes::TMemoryStream> respStream(
                new System::Classes::TMemoryStream());
            std::unique_ptr<THttpWebAbortBridge> bridge(new THttpWebAbortBridge());
            bridge->CancelFlag = ACancelFlag;
            bridge->MaxBytes = kMaxHttpDownloadBytes;
            httpClient->OnReceiveData = bridge->HandleReceiveData;

            System::Net::Httpclient::_di_IHTTPResponse httpResp =
                httpClient->Get(AUrl, respStream.get(), AHeaders);
            httpClient->OnReceiveData = nullptr;

            if (ACancelFlag && ACancelFlag->load())
            {
                AOutError = L"Cancelled.";
                return false;
            }
            if (!httpResp)
            {
                AOutError = L"No HTTP response returned.";
                return false;
            }

            AOutStatusCode = httpResp->StatusCode;
            AOutStatusText = httpResp->StatusText;
            if (respStream->Size > 0 && respStream->Memory != nullptr)
            {
                AOutBody = Utf8BytesToUnicode(
                    static_cast<const char*>(respStream->Memory),
                    static_cast<size_t>(respStream->Size));
            }
            return true;
        }
        catch (const System::Sysutils::Exception& ex)
        {
            AOutError = ex.Message;
            return false;
        }
        catch (const std::exception& ex)
        {
            AOutError = System::UnicodeString(ex.what());
            return false;
        }
        catch (...)
        {
            AOutError = L"Unknown exception during HTTP GET.";
            return false;
        }
    }

    bool __fastcall ParseGitHubTarget(
        const System::UnicodeString& ARepoInput,
        const System::UnicodeString& APathArg,
        const System::UnicodeString& ABranchArg,
        System::UnicodeString& AOutOwner,
        System::UnicodeString& AOutRepo,
        System::UnicodeString& AOutBranch,
        System::UnicodeString& AOutPath)
    {
        System::UnicodeString raw = ARepoInput.Trim();
        AOutBranch = ABranchArg.Trim();
        AOutPath = APathArg.Trim();

        const System::UnicodeString lower = System::Sysutils::LowerCase(raw);
        if (lower.Pos(L"github.com/") > 0)
        {
            const int idx = lower.Pos(L"github.com/");
            raw = raw.SubString(idx + 11, raw.Length() - idx - 10);
        }

        const int qPos = raw.Pos(L"?");
        if (qPos > 0) raw = raw.SubString(1, qPos - 1);
        const int hPos = raw.Pos(L"#");
        if (hPos > 0) raw = raw.SubString(1, hPos - 1);

        std::unique_ptr<System::Classes::TStringList> parts(new System::Classes::TStringList());
        parts->Delimiter = L'/';
        parts->StrictDelimiter = true;
        parts->DelimitedText = raw;

        std::vector<System::UnicodeString> segs;
        for (int i = 0; i < parts->Count; ++i)
        {
            const System::UnicodeString s = parts->Strings[i].Trim();
            if (!s.IsEmpty())
            {
                segs.push_back(s);
            }
        }
        if (segs.size() < 2)
        {
            return false;
        }

        AOutOwner = segs[0];
        AOutRepo = segs[1];
        if (AOutRepo.Length() > 4 &&
            System::Sysutils::SameText(AOutRepo.SubString(AOutRepo.Length() - 3, 4), L".git"))
        {
            AOutRepo = AOutRepo.SubString(1, AOutRepo.Length() - 4);
        }

        if (segs.size() >= 4 &&
            (System::Sysutils::SameText(segs[2], L"tree") ||
             System::Sysutils::SameText(segs[2], L"blob")))
        {
            if (AOutBranch.IsEmpty())
            {
                AOutBranch = segs[3];
            }
            if (AOutPath.IsEmpty() && segs.size() > 4)
            {
                for (size_t i = 4; i < segs.size(); ++i)
                {
                    if (!AOutPath.IsEmpty()) AOutPath += L"/";
                    AOutPath += segs[i];
                }
            }
        }

        while (!AOutPath.IsEmpty() && AOutPath[1] == L'/')
        {
            AOutPath.Delete(1, 1);
        }
        return !AOutOwner.IsEmpty() && !AOutRepo.IsEmpty();
    }

    System::UnicodeString __fastcall EncodeGitHubContentPath(const System::UnicodeString& APath)
    {
        if (APath.Trim().IsEmpty())
        {
            return L"";
        }
        std::unique_ptr<System::Classes::TStringList> parts(new System::Classes::TStringList());
        parts->Delimiter = L'/';
        parts->StrictDelimiter = true;
        parts->DelimitedText = APath;

        System::UnicodeString out;
        for (int i = 0; i < parts->Count; ++i)
        {
            const System::UnicodeString seg = parts->Strings[i].Trim();
            if (seg.IsEmpty()) continue;
            if (!out.IsEmpty()) out += L"/";
            out += UrlEncodeUtf8(seg, false);
        }
        return out;
    }

    System::Net::Urlclient::TNetHeaders __fastcall BuildGitHubHeaders(const System::UnicodeString& AToken)
    {
        System::Net::Urlclient::TNetHeaders headers;
        const bool hasTok = !AToken.Trim().IsEmpty();
        headers.Length = hasTok ? 2 : 1;
        headers[0] = System::Net::Urlclient::TNameValuePair(
            L"Accept", L"application/vnd.github+json");
        if (hasTok)
        {
            headers[1] = System::Net::Urlclient::TNameValuePair(
                L"Authorization", L"Bearer " + AToken.Trim());
        }
        return headers;
    }

    System::UnicodeString __fastcall ExtractHtmlAttr(
        const std::wstring& ATagW,
        const std::wstring& AAttrNameLower)
    {
        std::wstring lower = ATagW;
        for (wchar_t& c : lower) c = static_cast<wchar_t>(std::towlower(c));

        const std::wstring needle = AAttrNameLower + L"=";
        const size_t pos = lower.find(needle);
        if (pos == std::wstring::npos)
        {
            return L"";
        }

        size_t vStart = pos + needle.size();
        while (vStart < ATagW.size() && std::iswspace(ATagW[vStart]) != 0) ++vStart;
        if (vStart >= ATagW.size()) return L"";

        const wchar_t quote = ATagW[vStart];
        if (quote == L'"' || quote == L'\'')
        {
            ++vStart;
            const size_t vEnd = ATagW.find(quote, vStart);
            if (vEnd == std::wstring::npos) return L"";
            return System::UnicodeString(DecodeHtmlEntitiesW(ATagW.substr(vStart, vEnd - vStart)).c_str());
        }

        size_t vEnd = vStart;
        while (vEnd < ATagW.size() && std::iswspace(ATagW[vEnd]) == 0 && ATagW[vEnd] != L'>') ++vEnd;
        return System::UnicodeString(DecodeHtmlEntitiesW(ATagW.substr(vStart, vEnd - vStart)).c_str());
    }

    System::UnicodeString __fastcall UnwrapDuckDuckGoHref(const System::UnicodeString& AHref)
    {
        System::UnicodeString href = AHref.Trim();
        if (href.SubString(1, 2) == L"//")
        {
            href = L"https:" + href;
        }
        const int uddgIdx = href.Pos(L"uddg=");
        if (uddgIdx > 0)
        {
            System::UnicodeString tail = href.SubString(uddgIdx + 5, href.Length() - uddgIdx - 4);
            const int ampIdx = tail.Pos(L"&");
            if (ampIdx > 0)
            {
                tail = tail.SubString(1, ampIdx - 1);
            }
            const System::UTF8String utf8Tail(tail);
            const System::UnicodeString decoded = UrlDecodeUtf8(
                std::string(utf8Tail.c_str(), static_cast<size_t>(utf8Tail.Length())));
            if (!decoded.Trim().IsEmpty())
            {
                return decoded.Trim();
            }
        }
        return href;
    }

    void __fastcall CollectExternalDirEntries(
        const System::UnicodeString& ABasedir,
        const System::UnicodeString& ACurDir,
        const System::UnicodeString& AFilterLower,
        bool ARecursive,
        int ADepth,
        int AMaxResults,
        System::Json::TJSONArray* AArr,
        int& ACount,
        bool& AOutTruncated)
    {
        if (AOutTruncated || ACount >= AMaxResults)
        {
            AOutTruncated = true;
            return;
        }

        System::Sysutils::TSearchRec sr;
        const System::UnicodeString pattern =
            System::Ioutils::TPath::Combine(ACurDir, L"*");
        if (System::Sysutils::FindFirst(pattern, System::Sysutils::faAnyFile, sr) != 0)
        {
            return;
        }

        std::vector<System::UnicodeString> subDirs;
        try
        {
            do
            {
                if (sr.Name == L"." || sr.Name == L"..")
                {
                    continue;
                }
                const System::UnicodeString lowerName = System::Sysutils::LowerCase(sr.Name);
                if (lowerName == L".git" || lowerName == L"node_modules" ||
                    lowerName == L"win64" || lowerName == L"win64x" ||
                    lowerName == L"win32" || lowerName == L"__history" ||
                    lowerName == L"__recovery")
                {
                    continue;
                }

                const System::UnicodeString fullPath =
                    System::Ioutils::TPath::Combine(ACurDir, sr.Name);
                const bool isDir = (sr.Attr & System::Sysutils::faDirectory) != 0;

                System::UnicodeString relPath = fullPath;
                if (fullPath.Length() > ABasedir.Length())
                {
                    relPath = fullPath.SubString(ABasedir.Length() + 1, fullPath.Length() - ABasedir.Length());
                    if (!relPath.IsEmpty() && (relPath[1] == L'\\' || relPath[1] == L'/'))
                    {
                        relPath.Delete(1, 1);
                    }
                }

                if (isDir)
                {
                    if (ARecursive && ADepth < 4)
                    {
                        subDirs.push_back(fullPath);
                    }
                }

                if (AFilterLower.IsEmpty() ||
                    System::Sysutils::LowerCase(relPath).Pos(AFilterLower) > 0)
                {
                    if (ACount >= AMaxResults)
                    {
                        AOutTruncated = true;
                        break;
                    }
                    System::Json::TJSONObject* entry = new System::Json::TJSONObject();
                    entry->AddPair(L"path", relPath);
                    entry->AddPair(L"full_path", fullPath);
                    entry->AddPair(L"type", System::UnicodeString(isDir ? L"dir" : L"file"));
                    if (!isDir)
                    {
                        entry->AddPair(L"size", new System::Json::TJSONNumber(static_cast<__int64>(sr.Size)));
                    }
                    AArr->AddElement(entry);
                    ++ACount;
                }
            }
            while (System::Sysutils::FindNext(sr) == 0);
        }
        catch (...)
        {
            System::Sysutils::FindClose(sr);
            throw;
        }
        System::Sysutils::FindClose(sr);

        for (const System::UnicodeString& sub : subDirs)
        {
            if (AOutTruncated) break;
            CollectExternalDirEntries(
                ABasedir, sub, AFilterLower, ARecursive, ADepth + 1, AMaxResults, AArr, ACount, AOutTruncated);
        }
    }

    bool __fastcall IsSearchableExternalSourceExt(const System::UnicodeString& AFileName)
    {
        const System::UnicodeString ext =
            System::Sysutils::LowerCase(System::Sysutils::ExtractFileExt(AFileName));
        return ext == L".cpp" || ext == L".c" || ext == L".cc" || ext == L".cxx" ||
               ext == L".h" || ext == L".hpp" || ext == L".hxx" || ext == L".inl" ||
               ext == L".pas" || ext == L".dpr" || ext == L".dpk" || ext == L".inc" ||
               ext == L".lpr" || ext == L".dfm" || ext == L".fmx" ||
               ext == L".cbproj" || ext == L".dproj" ||
               ext == L".txt" || ext == L".md" || ext == L".xml" || ext == L".json";
    }

    void __fastcall CollectExternalSearchableFiles(
        const System::UnicodeString& ABasedir,
        const System::UnicodeString& ACurDir,
        const System::UnicodeString& AFilterLower,
        bool ARecursive,
        int ADepth,
        int AMaxFiles,
        std::vector<System::UnicodeString>& AOutFiles)
    {
        if (static_cast<int>(AOutFiles.size()) >= AMaxFiles)
        {
            return;
        }

        System::Sysutils::TSearchRec sr;
        const System::UnicodeString pattern =
            System::Ioutils::TPath::Combine(ACurDir, L"*");
        if (System::Sysutils::FindFirst(pattern, System::Sysutils::faAnyFile, sr) != 0)
        {
            return;
        }

        std::vector<System::UnicodeString> subDirs;
        try
        {
            do
            {
                if (sr.Name == L"." || sr.Name == L"..")
                {
                    continue;
                }
                const System::UnicodeString lowerName = System::Sysutils::LowerCase(sr.Name);
                if (lowerName == L".git" || lowerName == L"node_modules" ||
                    lowerName == L"win64" || lowerName == L"win64x" ||
                    lowerName == L"win32" || lowerName == L"__history" ||
                    lowerName == L"__recovery")
                {
                    continue;
                }

                const System::UnicodeString fullPath =
                    System::Ioutils::TPath::Combine(ACurDir, sr.Name);
                const bool isDir = (sr.Attr & System::Sysutils::faDirectory) != 0;
                if (isDir)
                {
                    if (ARecursive && ADepth < 5)
                    {
                        subDirs.push_back(fullPath);
                    }
                    continue;
                }

                if (sr.Size <= 0 || sr.Size > 1048576 || !IsSearchableExternalSourceExt(sr.Name))
                {
                    continue;
                }

                System::UnicodeString relPath = fullPath;
                if (fullPath.Length() > ABasedir.Length())
                {
                    relPath = fullPath.SubString(ABasedir.Length() + 1, fullPath.Length() - ABasedir.Length());
                    if (!relPath.IsEmpty() && (relPath[1] == L'\\' || relPath[1] == L'/'))
                    {
                        relPath.Delete(1, 1);
                    }
                }

                if (!AFilterLower.IsEmpty() &&
                    System::Sysutils::LowerCase(relPath).Pos(AFilterLower) <= 0)
                {
                    continue;
                }

                AOutFiles.push_back(fullPath);
                if (static_cast<int>(AOutFiles.size()) >= AMaxFiles)
                {
                    break;
                }
            }
            while (System::Sysutils::FindNext(sr) == 0);
        }
        catch (...)
        {
            System::Sysutils::FindClose(sr);
            throw;
        }
        System::Sysutils::FindClose(sr);

        for (const System::UnicodeString& sub : subDirs)
        {
            if (static_cast<int>(AOutFiles.size()) >= AMaxFiles)
            {
                break;
            }
            CollectExternalSearchableFiles(
                ABasedir, sub, AFilterLower, ARecursive, ADepth + 1, AMaxFiles, AOutFiles);
        }
    }
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TWebToolHelper::ExecuteListExternalDir(
    const System::UnicodeString& AArgumentsJson)
{
    std::unique_ptr<System::Json::TJSONValue> argVal(
        System::Json::TJSONObject::ParseJSONValue(AArgumentsJson));
    System::Json::TJSONObject* argObj =
        dynamic_cast<System::Json::TJSONObject*>(argVal.get());

    bool hasPath = false;
    System::UnicodeString dirPath = GetJsonStringSafe(argObj, L"path", &hasPath).Trim();
    if (!hasPath || dirPath.IsEmpty())
    {
        return MakeErrorJson(L"Missing required argument 'path'.");
    }

    if (!System::Sysutils::DirectoryExists(dirPath))
    {
        return MakeErrorJson(L"Directory does not exist: " + dirPath);
    }

    const System::UnicodeString fullBase = System::Ioutils::TPath::GetFullPath(dirPath);
    const System::UnicodeString filterLower =
        System::Sysutils::LowerCase(GetJsonStringSafe(argObj, L"filter").Trim());
    const bool recursive = GetJsonBoolSafe(argObj, L"recursive", true);
    const int maxResults = std::max(1, std::min(200, GetJsonIntSafe(argObj, L"max_results", 80)));

    std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
    root->AddPair(L"path", fullBase);

    System::Json::TJSONArray* entriesArr = new System::Json::TJSONArray();
    int entryCount = 0;
    bool truncated = false;
    CollectExternalDirEntries(
        fullBase, fullBase, filterLower, recursive, 0, maxResults, entriesArr, entryCount, truncated);

    root->AddPair(L"entry_count", new System::Json::TJSONNumber(entryCount));
    root->AddPair(L"truncated", new System::Json::TJSONBool(truncated));
    root->AddPair(L"entries", entriesArr);
    return root->ToJSON();
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TWebToolHelper::ExecuteSearchExternalDir(
    const System::UnicodeString& AArgumentsJson)
{
    std::unique_ptr<System::Json::TJSONValue> argVal(
        System::Json::TJSONObject::ParseJSONValue(AArgumentsJson));
    System::Json::TJSONObject* argObj =
        dynamic_cast<System::Json::TJSONObject*>(argVal.get());

    bool hasPath = false;
    System::UnicodeString dirPath = GetJsonStringSafe(argObj, L"path", &hasPath).Trim();
    if (!hasPath || dirPath.IsEmpty())
    {
        return MakeErrorJson(L"Missing required argument 'path'.");
    }

    if (!System::Sysutils::DirectoryExists(dirPath))
    {
        return MakeErrorJson(L"Directory does not exist: " + dirPath);
    }

    bool hasQuery = false;
    System::UnicodeString query = GetJsonStringSafe(argObj, L"query", &hasQuery).Trim();
    if (!hasQuery || query.IsEmpty())
    {
        query = GetJsonStringSafe(argObj, L"pattern", &hasQuery).Trim();
    }
    if (!hasQuery || query.IsEmpty())
    {
        query = GetJsonStringSafe(argObj, L"text", &hasQuery).Trim();
    }
    if (query.IsEmpty())
    {
        return MakeErrorJson(L"Missing required argument 'query'.");
    }

    const System::UnicodeString fullBase = System::Ioutils::TPath::GetFullPath(dirPath);
    const bool caseSensitive = GetJsonBoolSafe(argObj, L"case_sensitive", false);
    const System::UnicodeString fileFilter =
        System::Sysutils::LowerCase(GetJsonStringSafe(argObj, L"file_filter").Trim());
    const bool recursive = GetJsonBoolSafe(argObj, L"recursive", true);
    const int maxResults = std::max(1, std::min(100, GetJsonIntSafe(argObj, L"max_results", 40)));

    std::vector<System::UnicodeString> candidateFiles;
    CollectExternalSearchableFiles(
        fullBase, fullBase, fileFilter, recursive, 0, 350, candidateFiles);

    const System::UnicodeString searchKey =
        caseSensitive ? query : System::Sysutils::LowerCase(query);
    const std::wstring searchW(searchKey.c_str(), static_cast<size_t>(searchKey.Length()));

    std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
    root->AddPair(L"path", fullBase);
    root->AddPair(L"query", query);
    root->AddPair(L"case_sensitive", new System::Json::TJSONBool(caseSensitive));

    System::Json::TJSONArray* matchesArr = new System::Json::TJSONArray();
    int matchCount = 0;
    int filesScanned = 0;
    bool truncated = false;

    for (const System::UnicodeString& fullPath : candidateFiles)
    {
        System::UnicodeString content;
        bool fromOpenBuffer = false;
        if (!TEditorHelper::ReadFileOrBuffer(fullPath, content, fromOpenBuffer))
        {
            continue;
        }
        ++filesScanned;

        System::UnicodeString relPath = fullPath;
        if (fullPath.Length() > fullBase.Length())
        {
            relPath = fullPath.SubString(fullBase.Length() + 1, fullPath.Length() - fullBase.Length());
            if (!relPath.IsEmpty() && (relPath[1] == L'\\' || relPath[1] == L'/'))
            {
                relPath.Delete(1, 1);
            }
        }

        std::unique_ptr<System::Classes::TStringList> lines(new System::Classes::TStringList());
        lines->Text = content;
        for (int i = 0; i < lines->Count; ++i)
        {
            const System::UnicodeString rawLine = lines->Strings[i];
            const System::UnicodeString hay =
                caseSensitive ? rawLine : System::Sysutils::LowerCase(rawLine);
            const std::wstring hayW(hay.c_str(), static_cast<size_t>(hay.Length()));

            if (hayW.find(searchW) != std::wstring::npos)
            {
                if (matchCount >= maxResults)
                {
                    truncated = true;
                    break;
                }

                System::UnicodeString snippet = rawLine.Trim();
                if (snippet.Length() > 220)
                {
                    snippet = snippet.SubString(1, 220) + L"...";
                }

                System::Json::TJSONObject* mObj = new System::Json::TJSONObject();
                mObj->AddPair(L"file", relPath);
                mObj->AddPair(L"full_path", fullPath);
                mObj->AddPair(L"line", new System::Json::TJSONNumber(i + 1));
                mObj->AddPair(L"text", snippet);
                matchesArr->AddElement(mObj);
                ++matchCount;
            }
        }

        if (truncated)
        {
            break;
        }
    }

    root->AddPair(L"files_scanned", new System::Json::TJSONNumber(filesScanned));
    root->AddPair(L"match_count", new System::Json::TJSONNumber(matchCount));
    root->AddPair(L"truncated", new System::Json::TJSONBool(truncated));
    root->AddPair(L"matches", matchesArr);
    return root->ToJSON();
}
//---------------------------------------------------------------------------

void __fastcall TWebToolHelper::ExecuteFetchUrlAsync(
    const System::UnicodeString& AArgumentsJson,
    const System::UnicodeString& AGitHubToken,
    const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
    const std::shared_ptr<std::atomic<bool>>& AAliveFlag,
    std::function<void(const System::UnicodeString& ResultJson)> AOnDone)
{
    std::unique_ptr<System::Json::TJSONValue> argVal(
        System::Json::TJSONObject::ParseJSONValue(AArgumentsJson));
    System::Json::TJSONObject* argObj =
        dynamic_cast<System::Json::TJSONObject*>(argVal.get());

    bool hasUrl = false;
    const System::UnicodeString reqUrl = GetJsonStringSafe(argObj, L"url", &hasUrl).Trim();
    const int reqStart = GetJsonIntSafe(argObj, L"start_line", 0);
    const int reqEnd = GetJsonIntSafe(argObj, L"end_line", 0);
    const bool wantRaw = GetJsonBoolSafe(argObj, L"raw", false);

    if (!hasUrl || reqUrl.IsEmpty())
    {
        if (AOnDone) AOnDone(MakeErrorJson(L"Missing required argument 'url'."));
        return;
    }

    System::UnicodeString blockReason;
    if (!IsAllowedPublicHttpUrl(reqUrl, blockReason))
    {
        if (AOnDone) AOnDone(MakeErrorJson(blockReason));
        return;
    }

    bool convertedBlob = false;
    const System::UnicodeString fetchUrl = NormalizeGitHubBlobUrl(reqUrl, convertedBlob);
    if (!IsAllowedPublicHttpUrl(fetchUrl, blockReason))
    {
        if (AOnDone) AOnDone(MakeErrorJson(blockReason));
        return;
    }

    std::shared_ptr<std::atomic<bool>> cancelFlag = ACancelFlag;
    std::shared_ptr<std::atomic<bool>> aliveFlag = AAliveFlag;
    const System::UnicodeString ghToken = AGitHubToken.Trim();

    System::Threading::TTask::Run(
        [reqUrl, fetchUrl, convertedBlob, reqStart, reqEnd, wantRaw, ghToken,
         cancelFlag, aliveFlag, AOnDone]() {
            System::UnicodeString resultJson;

            std::wstring scheme;
            std::wstring host;
            std::wstring path;
            ParseHttpUrl(fetchUrl, scheme, host, path);
            const bool isGitHubHost =
                (host == L"raw.githubusercontent.com" || host == L"api.github.com");

            System::Net::Urlclient::TNetHeaders headers;
            if (isGitHubHost && !ghToken.IsEmpty())
            {
                headers.Length = 2;
                headers[0] = System::Net::Urlclient::TNameValuePair(L"Accept", L"text/plain, text/html, application/json, */*");
                headers[1] = System::Net::Urlclient::TNameValuePair(L"Authorization", L"Bearer " + ghToken);
            }
            else
            {
                headers.Length = 1;
                headers[0] = System::Net::Urlclient::TNameValuePair(L"Accept", L"text/html, text/plain, application/json, */*");
            }

            int statusCode = 0;
            System::UnicodeString statusText;
            System::UnicodeString body;
            System::UnicodeString errText;
            if (!ExecuteHttpGet(fetchUrl, headers, 20000, cancelFlag, statusCode, statusText, body, errText))
            {
                resultJson = MakeErrorJson(L"fetch_url failed: " + errText);
            }
            else if (statusCode < 200 || statusCode >= 300)
            {
                resultJson = MakeErrorJson(
                    L"HTTP " + System::Sysutils::IntToStr(statusCode) + L" " + statusText +
                    L" while fetching " + fetchUrl);
            }
            else
            {
                const bool htmlCleaned = !wantRaw && LooksLikeHtmlBody(fetchUrl, body);
                const System::UnicodeString processed =
                    htmlCleaned ? StripHtmlToReadableText(body) : body;

                int totalLines = 1;
                int startLine = 1;
                int endLine = 1;
                bool truncated = false;
                const System::UnicodeString finalContent = SliceLinesAndCap(
                    processed, reqStart, reqEnd, 16000, totalLines, startLine, endLine, truncated);

                std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
                root->AddPair(L"url", reqUrl);
                root->AddPair(L"fetched_url", fetchUrl);
                root->AddPair(L"normalized_from_github_blob", new System::Json::TJSONBool(convertedBlob));
                root->AddPair(L"http_status", new System::Json::TJSONNumber(statusCode));
                root->AddPair(L"is_html_cleaned", new System::Json::TJSONBool(htmlCleaned));
                root->AddPair(L"line_count", new System::Json::TJSONNumber(totalLines));
                root->AddPair(L"start_line", new System::Json::TJSONNumber(startLine));
                root->AddPair(L"end_line", new System::Json::TJSONNumber(endLine));
                root->AddPair(L"truncated", new System::Json::TJSONBool(truncated));
                root->AddPair(L"content", finalContent);
                resultJson = root->ToJSON();
            }

            System::Classes::TThread::Queue(
                nullptr,
                [aliveFlag, cancelFlag, AOnDone, resultJson]() {
                    if (aliveFlag && !aliveFlag->load()) return;
                    if (cancelFlag && cancelFlag->load()) return;
                    if (AOnDone) AOnDone(resultJson);
                });
        });
}
//---------------------------------------------------------------------------

void __fastcall TWebToolHelper::ExecuteGitHubBrowseAsync(
    const System::UnicodeString& AArgumentsJson,
    const System::UnicodeString& AGitHubToken,
    const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
    const std::shared_ptr<std::atomic<bool>>& AAliveFlag,
    std::function<void(const System::UnicodeString& ResultJson)> AOnDone)
{
    std::unique_ptr<System::Json::TJSONValue> argVal(
        System::Json::TJSONObject::ParseJSONValue(AArgumentsJson));
    System::Json::TJSONObject* argObj =
        dynamic_cast<System::Json::TJSONObject*>(argVal.get());

    const System::UnicodeString repoArg = GetJsonStringSafe(argObj, L"repo").Trim();
    const System::UnicodeString pathArg = GetJsonStringSafe(argObj, L"path").Trim();
    const System::UnicodeString branchArg = GetJsonStringSafe(argObj, L"branch").Trim();
    const System::UnicodeString queryArg = GetJsonStringSafe(argObj, L"query").Trim();
    const int reqStart = GetJsonIntSafe(argObj, L"start_line", 0);
    const int reqEnd = GetJsonIntSafe(argObj, L"end_line", 0);

    System::UnicodeString owner;
    System::UnicodeString repo;
    System::UnicodeString branch;
    System::UnicodeString subPath;
    if (!ParseGitHubTarget(repoArg, pathArg, branchArg, owner, repo, branch, subPath))
    {
        if (AOnDone) AOnDone(MakeErrorJson(L"Invalid GitHub 'repo'. Expected 'owner/repo' or https://github.com/owner/repo."));
        return;
    }

    std::shared_ptr<std::atomic<bool>> cancelFlag = ACancelFlag;
    std::shared_ptr<std::atomic<bool>> aliveFlag = AAliveFlag;
    const System::UnicodeString ghToken = AGitHubToken.Trim();

    System::Threading::TTask::Run(
        [owner, repo, branch, subPath, queryArg, reqStart, reqEnd, ghToken,
         cancelFlag, aliveFlag, AOnDone]() {
            System::UnicodeString resultJson;
            const System::Net::Urlclient::TNetHeaders headers = BuildGitHubHeaders(ghToken);

            if (!queryArg.IsEmpty())
            {
                // Режим поиска по всему дереву репозитория через Git Trees API
                System::UnicodeString targetBranch = branch;
                if (targetBranch.IsEmpty())
                {
                    const System::UnicodeString metaUrl =
                        L"https://api.github.com/repos/" + UrlEncodeUtf8(owner, false) +
                        L"/" + UrlEncodeUtf8(repo, false);
                    int metaStatusCode = 0;
                    System::UnicodeString metaStatusText;
                    System::UnicodeString metaBody;
                    System::UnicodeString metaErr;
                    if (ExecuteHttpGet(metaUrl, headers, 15000, cancelFlag, metaStatusCode, metaStatusText, metaBody, metaErr) &&
                        metaStatusCode >= 200 && metaStatusCode < 300)
                    {
                        std::unique_ptr<System::Json::TJSONValue> metaVal(
                            System::Json::TJSONObject::ParseJSONValue(metaBody));
                        if (System::Json::TJSONObject* metaObj =
                                dynamic_cast<System::Json::TJSONObject*>(metaVal.get()))
                        {
                            targetBranch = GetJsonStringSafe(metaObj, L"default_branch");
                        }
                    }
                    if (targetBranch.IsEmpty())
                    {
                        targetBranch = L"main";
                    }
                }

                const System::UnicodeString treeUrl =
                    L"https://api.github.com/repos/" + UrlEncodeUtf8(owner, false) +
                    L"/" + UrlEncodeUtf8(repo, false) +
                    L"/git/trees/" + UrlEncodeUtf8(targetBranch, false) + L"?recursive=1";

                int statusCode = 0;
                System::UnicodeString statusText, treeBody, errText;
                if (!ExecuteHttpGet(treeUrl, headers, 20000, cancelFlag, statusCode, statusText, treeBody, errText))
                {
                    resultJson = MakeErrorJson(L"GitHub tree request failed: " + errText);
                }
                else if (statusCode < 200 || statusCode >= 300)
                {
                    resultJson = MakeErrorJson(
                        L"GitHub API HTTP " + System::Sysutils::IntToStr(statusCode) + L" " + statusText);
                }
                else
                {
                    std::unique_ptr<System::Json::TJSONValue> treeVal(
                        System::Json::TJSONObject::ParseJSONValue(treeBody));
                    System::Json::TJSONObject* treeObj =
                        dynamic_cast<System::Json::TJSONObject*>(treeVal.get());
                    System::Json::TJSONArray* treeArr = treeObj
                        ? dynamic_cast<System::Json::TJSONArray*>(treeObj->GetValue(L"tree"))
                        : nullptr;

                    if (treeArr == nullptr)
                    {
                        resultJson = MakeErrorJson(L"Unexpected GitHub tree JSON response.");
                    }
                    else
                    {
                        const System::UnicodeString qLower = System::Sysutils::LowerCase(queryArg);
                        std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
                        root->AddPair(L"repo", owner + L"/" + repo);
                        root->AddPair(L"branch", targetBranch);
                        root->AddPair(L"query", queryArg);

                        System::Json::TJSONArray* matchesArr = new System::Json::TJSONArray();
                        int count = 0;
                        bool truncated = false;
                        for (int i = 0; i < treeArr->Count; ++i)
                        {
                            System::Json::TJSONObject* item =
                                dynamic_cast<System::Json::TJSONObject*>(treeArr->Items[i]);
                            if (item == nullptr) continue;

                            const System::UnicodeString p = GetJsonStringSafe(item, L"path");
                            const System::UnicodeString tp = GetJsonStringSafe(item, L"type");
                            if (!subPath.IsEmpty() &&
                                System::Sysutils::LowerCase(p).Pos(System::Sysutils::LowerCase(subPath)) != 1)
                            {
                                continue;
                            }
                            if (System::Sysutils::LowerCase(p).Pos(qLower) > 0)
                            {
                                if (count >= 80)
                                {
                                    truncated = true;
                                    break;
                                }
                                System::Json::TJSONObject* mObj = new System::Json::TJSONObject();
                                mObj->AddPair(L"path", p);
                                mObj->AddPair(L"type", tp);
                                matchesArr->AddElement(mObj);
                                ++count;
                            }
                        }

                        root->AddPair(L"match_count", new System::Json::TJSONNumber(count));
                        root->AddPair(L"truncated", new System::Json::TJSONBool(truncated));
                        root->AddPair(L"matches", matchesArr);
                        resultJson = root->ToJSON();
                    }
                }
            }
            else
            {
                // Режим обзора папки или чтения файла через Contents API
                const System::UnicodeString encodedPath = EncodeGitHubContentPath(subPath);
                System::UnicodeString apiUrl =
                    L"https://api.github.com/repos/" + UrlEncodeUtf8(owner, false) +
                    L"/" + UrlEncodeUtf8(repo, false) + L"/contents";
                if (!encodedPath.IsEmpty())
                {
                    apiUrl += L"/" + encodedPath;
                }
                if (!branch.IsEmpty())
                {
                    apiUrl += L"?ref=" + UrlEncodeUtf8(branch, false);
                }

                int statusCode = 0;
                System::UnicodeString statusText, apiBody, errText;
                if (!ExecuteHttpGet(apiUrl, headers, 20000, cancelFlag, statusCode, statusText, apiBody, errText))
                {
                    resultJson = MakeErrorJson(L"GitHub contents request failed: " + errText);
                }
                else if (statusCode < 200 || statusCode >= 300)
                {
                    resultJson = MakeErrorJson(
                        L"GitHub API HTTP " + System::Sysutils::IntToStr(statusCode) + L" " + statusText);
                }
                else
                {
                    std::unique_ptr<System::Json::TJSONValue> parsedVal(
                        System::Json::TJSONObject::ParseJSONValue(apiBody));

                    if (System::Json::TJSONArray* dirArr =
                            dynamic_cast<System::Json::TJSONArray*>(parsedVal.get()))
                    {
                        std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
                        root->AddPair(L"repo", owner + L"/" + repo);
                        root->AddPair(L"path", subPath.IsEmpty() ? System::UnicodeString(L"/") : subPath);
                        root->AddPair(L"kind", System::UnicodeString(L"directory"));

                        System::Json::TJSONArray* entriesArr = new System::Json::TJSONArray();
                        const int maxEntries = std::min(150, dirArr->Count);
                        for (int i = 0; i < maxEntries; ++i)
                        {
                            System::Json::TJSONObject* item =
                                dynamic_cast<System::Json::TJSONObject*>(dirArr->Items[i]);
                            if (item == nullptr) continue;

                            System::Json::TJSONObject* outItem = new System::Json::TJSONObject();
                            outItem->AddPair(L"name", GetJsonStringSafe(item, L"name"));
                            outItem->AddPair(L"path", GetJsonStringSafe(item, L"path"));
                            outItem->AddPair(L"type", GetJsonStringSafe(item, L"type"));
                            outItem->AddPair(L"size", new System::Json::TJSONNumber(GetJsonIntSafe(item, L"size", 0)));
                            entriesArr->AddElement(outItem);
                        }

                        root->AddPair(L"entry_count", new System::Json::TJSONNumber(maxEntries));
                        root->AddPair(L"truncated", new System::Json::TJSONBool(dirArr->Count > maxEntries));
                        root->AddPair(L"entries", entriesArr);
                        resultJson = root->ToJSON();
                    }
                    else if (System::Json::TJSONObject* fileObj =
                                 dynamic_cast<System::Json::TJSONObject*>(parsedVal.get()))
                    {
                        System::UnicodeString fileContent;
                        const System::UnicodeString encoding = GetJsonStringSafe(fileObj, L"encoding");
                        const System::UnicodeString b64 = GetJsonStringSafe(fileObj, L"content");
                        const System::UnicodeString downloadUrl = GetJsonStringSafe(fileObj, L"download_url");

                        if (System::Sysutils::SameText(encoding, L"base64") && !b64.Trim().IsEmpty())
                        {
                            fileContent = DecodeBase64Utf8(b64);
                        }
                        else if (!downloadUrl.IsEmpty())
                        {
                            int dlCode = 0;
                            System::UnicodeString dlStatus, dlErr;
                            ExecuteHttpGet(
                                downloadUrl, headers, 20000, cancelFlag, dlCode, dlStatus, fileContent, dlErr);
                        }

                        int totalLines = 1, startLine = 1, endLine = 1;
                        bool truncated = false;
                        const System::UnicodeString finalContent = SliceLinesAndCap(
                            fileContent, reqStart, reqEnd, 16000, totalLines, startLine, endLine, truncated);

                        std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
                        root->AddPair(L"repo", owner + L"/" + repo);
                        root->AddPair(L"path", GetJsonStringSafe(fileObj, L"path"));
                        root->AddPair(L"kind", System::UnicodeString(L"file"));
                        root->AddPair(L"line_count", new System::Json::TJSONNumber(totalLines));
                        root->AddPair(L"start_line", new System::Json::TJSONNumber(startLine));
                        root->AddPair(L"end_line", new System::Json::TJSONNumber(endLine));
                        root->AddPair(L"truncated", new System::Json::TJSONBool(truncated));
                        root->AddPair(L"content", finalContent);
                        resultJson = root->ToJSON();
                    }
                    else
                    {
                        resultJson = MakeErrorJson(L"Unexpected GitHub API JSON format.");
                    }
                }
            }

            System::Classes::TThread::Queue(
                nullptr,
                [aliveFlag, cancelFlag, AOnDone, resultJson]() {
                    if (aliveFlag && !aliveFlag->load()) return;
                    if (cancelFlag && cancelFlag->load()) return;
                    if (AOnDone) AOnDone(resultJson);
                });
        });
}
//---------------------------------------------------------------------------

void __fastcall TWebToolHelper::ExecuteSearchWebAsync(
    const System::UnicodeString& AArgumentsJson,
    const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
    const std::shared_ptr<std::atomic<bool>>& AAliveFlag,
    std::function<void(const System::UnicodeString& ResultJson)> AOnDone)
{
    std::unique_ptr<System::Json::TJSONValue> argVal(
        System::Json::TJSONObject::ParseJSONValue(AArgumentsJson));
    System::Json::TJSONObject* argObj =
        dynamic_cast<System::Json::TJSONObject*>(argVal.get());

    bool hasQuery = false;
    const System::UnicodeString query = GetJsonStringSafe(argObj, L"query", &hasQuery).Trim();
    const int maxResults = std::max(1, std::min(12, GetJsonIntSafe(argObj, L"max_results", 8)));

    if (!hasQuery || query.IsEmpty())
    {
        if (AOnDone) AOnDone(MakeErrorJson(L"Missing required argument 'query'."));
        return;
    }

    std::shared_ptr<std::atomic<bool>> cancelFlag = ACancelFlag;
    std::shared_ptr<std::atomic<bool>> aliveFlag = AAliveFlag;

    System::Threading::TTask::Run(
        [query, maxResults, cancelFlag, aliveFlag, AOnDone]() {
            System::UnicodeString resultJson;
            const System::UnicodeString searchUrl =
                L"https://html.duckduckgo.com/html/?q=" + UrlEncodeUtf8(query, true);

            System::Net::Urlclient::TNetHeaders headers;
            headers.Length = 2;
            headers[0] = System::Net::Urlclient::TNameValuePair(L"Accept", L"text/html,*/*");
            headers[1] = System::Net::Urlclient::TNameValuePair(L"Accept-Language", L"en-US,en;q=0.9,ru;q=0.8");

            int statusCode = 0;
            System::UnicodeString statusText, htmlBody, errText;
            if (!ExecuteHttpGet(searchUrl, headers, 20000, cancelFlag, statusCode, statusText, htmlBody, errText))
            {
                resultJson = MakeErrorJson(L"search_web failed: " + errText);
            }
            else if (statusCode < 200 || statusCode >= 300)
            {
                resultJson = MakeErrorJson(
                    L"Search HTTP " + System::Sysutils::IntToStr(statusCode) + L" " + statusText);
            }
            else
            {
                const std::wstring raw(htmlBody.c_str(), static_cast<size_t>(htmlBody.Length()));
                std::wstring lower = raw;
                for (wchar_t& c : lower) c = static_cast<wchar_t>(std::towlower(c));

                std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
                root->AddPair(L"query", query);
                System::Json::TJSONArray* resArr = new System::Json::TJSONArray();

                int count = 0;
                size_t scanPos = 0;
                while (count < maxResults)
                {
                    const size_t clsPos = lower.find(L"result__a", scanPos);
                    if (clsPos == std::wstring::npos)
                    {
                        break;
                    }

                    const size_t aOpen = lower.rfind(L"<a", clsPos);
                    const size_t aTagEnd = raw.find(L'>', clsPos);
                    const size_t aClose = (aTagEnd != std::wstring::npos)
                        ? lower.find(L"</a>", aTagEnd + 1)
                        : std::wstring::npos;
                    if (aOpen == std::wstring::npos || aTagEnd == std::wstring::npos || aClose == std::wstring::npos)
                    {
                        scanPos = clsPos + 9;
                        continue;
                    }

                    const std::wstring openTag = raw.substr(aOpen, aTagEnd - aOpen + 1);
                    const System::UnicodeString href = UnwrapDuckDuckGoHref(ExtractHtmlAttr(openTag, L"href"));
                    const System::UnicodeString title = StripHtmlToReadableText(
                        System::UnicodeString(raw.substr(aTagEnd + 1, aClose - aTagEnd - 1).c_str()));

                    const size_t nextCls = lower.find(L"result__a", aClose + 4);
                    const size_t searchBound = (nextCls == std::wstring::npos) ? raw.size() : nextCls;

                    System::UnicodeString snippet;
                    const size_t snipCls = lower.find(L"result__snippet", aClose + 4);
                    if (snipCls != std::wstring::npos && snipCls < searchBound)
                    {
                        const size_t snipStart = raw.find(L'>', snipCls);
                        if (snipStart != std::wstring::npos && snipStart < searchBound)
                        {
                            size_t snipEnd = lower.find(L"</a>", snipStart + 1);
                            const size_t divEnd = lower.find(L"</div>", snipStart + 1);
                            if (snipEnd == std::wstring::npos || (divEnd != std::wstring::npos && divEnd < snipEnd))
                            {
                                snipEnd = divEnd;
                            }
                            if (snipEnd != std::wstring::npos && snipEnd <= searchBound)
                            {
                                snippet = StripHtmlToReadableText(
                                    System::UnicodeString(raw.substr(snipStart + 1, snipEnd - snipStart - 1).c_str()));
                            }
                        }
                    }

                    if (!href.IsEmpty() && !title.IsEmpty())
                    {
                        System::Json::TJSONObject* rObj = new System::Json::TJSONObject();
                        rObj->AddPair(L"title", title);
                        rObj->AddPair(L"url", href);
                        rObj->AddPair(L"snippet", snippet);
                        resArr->AddElement(rObj);
                        ++count;
                    }

                    scanPos = aClose + 4;
                }

                root->AddPair(L"result_count", new System::Json::TJSONNumber(count));
                root->AddPair(L"results", resArr);
                resultJson = root->ToJSON();
            }

            System::Classes::TThread::Queue(
                nullptr,
                [aliveFlag, cancelFlag, AOnDone, resultJson]() {
                    if (aliveFlag && !aliveFlag->load()) return;
                    if (cancelFlag && cancelFlag->load()) return;
                    if (AOnDone) AOnDone(resultJson);
                });
        });
}
//---------------------------------------------------------------------------
