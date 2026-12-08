//---------------------------------------------------------------------------
#pragma hdrstop

#include "CompilerErrorFixer.h"
#include "EditorHelper.h"
#include "AgentLLMClient.h"
#include <System.IOUtils.hpp>
#include <System.SysUtils.hpp>
#include <System.Threading.hpp>
#include <Winapi.Windows.hpp>
#include <algorithm>
#include <cstdlib>
#include <string>
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

namespace
{
    const wchar_t* kEditorLocalMenuCategory = L"CppAgentEditorFix";

    bool __fastcall IsAsciiDigit(wchar_t ACh)
    {
        return ACh >= L'0' && ACh <= L'9';
    }

    System::UnicodeString __fastcall DecodeProcessOutputBytes(const std::string& ABytes)
    {
        if (ABytes.empty())
        {
            return L"";
        }

        int wideLen = MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS,
            ABytes.data(), static_cast<int>(ABytes.size()),
            nullptr, 0);
        UINT codePage = CP_UTF8;
        DWORD flags = MB_ERR_INVALID_CHARS;

        if (wideLen <= 0)
        {
            codePage = CP_ACP;
            flags = 0;
            wideLen = MultiByteToWideChar(
                codePage, flags,
                ABytes.data(), static_cast<int>(ABytes.size()),
                nullptr, 0);
        }

        if (wideLen <= 0)
        {
            return L"";
        }

        std::wstring wideStr(static_cast<size_t>(wideLen), L'\0');
        MultiByteToWideChar(
            codePage, flags,
            ABytes.data(), static_cast<int>(ABytes.size()),
            &wideStr[0], wideLen);

        return System::UnicodeString(wideStr.c_str(), wideLen);
    }

    System::UnicodeString __fastcall LocateRsVarsBat()
    {
        const System::UnicodeString bdsDir = System::Sysutils::GetEnvironmentVariable(L"BDS");
        if (!bdsDir.IsEmpty())
        {
            const System::UnicodeString candidate =
                System::Ioutils::TPath::Combine(bdsDir, L"bin\\rsvars.bat");
            if (System::Sysutils::FileExists(candidate))
            {
                return candidate;
            }
        }

        wchar_t exePathBuf[MAX_PATH] = {};
        const DWORD exePathLen = GetModuleFileNameW(nullptr, exePathBuf, MAX_PATH);
        const System::UnicodeString exeFile =
            (exePathLen > 0) ? System::UnicodeString(exePathBuf, static_cast<int>(exePathLen))
                             : System::UnicodeString();
        const System::UnicodeString exeDir =
            System::Sysutils::ExcludeTrailingPathDelimiter(
                System::Sysutils::ExtractFilePath(exeFile));
        const System::UnicodeString studioRoot =
            System::Sysutils::ExtractFileDir(exeDir);
        if (!studioRoot.IsEmpty())
        {
            const System::UnicodeString candidate =
                System::Ioutils::TPath::Combine(studioRoot, L"bin\\rsvars.bat");
            if (System::Sysutils::FileExists(candidate))
            {
                return candidate;
            }
        }

        return L"";
    }

    System::UnicodeString __fastcall ResolveDiagnosticFilePath(
        const System::UnicodeString& ARawPath,
        const System::UnicodeString& AProjectDir)
    {
        System::UnicodeString cleaned = ARawPath.Trim();
        if (cleaned.IsEmpty())
        {
            return L"";
        }

        cleaned = System::Sysutils::StringReplace(
            cleaned, L"/", L"\\",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);

        if (System::Ioutils::TPath::IsPathRooted(cleaned))
        {
            try
            {
                return System::Ioutils::TPath::GetFullPath(cleaned);
            }
            catch (...)
            {
                return cleaned;
            }
        }

        if (!AProjectDir.IsEmpty())
        {
            const System::UnicodeString combined =
                System::Ioutils::TPath::Combine(AProjectDir, cleaned);
            try
            {
                const System::UnicodeString full = System::Ioutils::TPath::GetFullPath(combined);
                if (System::Sysutils::FileExists(full))
                {
                    return full;
                }
                return full;
            }
            catch (...)
            {
                return combined;
            }
        }

        return cleaned;
    }

    bool __fastcall ParseLineColParen(
        const System::UnicodeString& AInside,
        int& AOutLine,
        int& AOutCol)
    {
        AOutLine = 0;
        AOutCol = 0;
        const System::UnicodeString s = AInside.Trim();
        if (s.IsEmpty())
        {
            return false;
        }

        const int commaPos = s.Pos(L",");
        if (commaPos > 0)
        {
            const System::UnicodeString lStr = s.SubString(1, commaPos - 1).Trim();
            const System::UnicodeString cStr = s.SubString(commaPos + 1, s.Length() - commaPos).Trim();
            int l = 0;
            int c = 0;
            if (System::Sysutils::TryStrToInt(lStr, l) && l > 0)
            {
                AOutLine = l;
                if (System::Sysutils::TryStrToInt(cStr, c) && c > 0)
                {
                    AOutCol = c;
                }
                return true;
            }
            return false;
        }

        int l = 0;
        if (System::Sysutils::TryStrToInt(s, l) && l > 0)
        {
            AOutLine = l;
            return true;
        }
        return false;
    }

    TDiagnosticSeverity __fastcall ClassifySeverityText(const System::UnicodeString& ALowerText)
    {
        if (ALowerText.Pos(L"fatal") > 0)
        {
            return TDiagnosticSeverity::Fatal;
        }
        if (ALowerText.Pos(L"error") > 0)
        {
            return TDiagnosticSeverity::Error;
        }
        if (ALowerText.Pos(L"warning") > 0)
        {
            return TDiagnosticSeverity::Warning;
        }
        return TDiagnosticSeverity::Hint;
    }

    int __fastcall SeverityRank(TDiagnosticSeverity ASeverity)
    {
        switch (ASeverity)
        {
            case TDiagnosticSeverity::Fatal: return 4;
            case TDiagnosticSeverity::Error: return 3;
            case TDiagnosticSeverity::Warning: return 2;
            case TDiagnosticSeverity::Hint:
            default:
                return 1;
        }
    }

    bool __fastcall AreSameDiagnostic(
        const TCompilerDiagnostic& A,
        const TCompilerDiagnostic& B)
    {
        if (A.Line != B.Line || A.Severity != B.Severity)
        {
            return false;
        }
        if (!System::Sysutils::SameText(A.Message.Trim(), B.Message.Trim()))
        {
            return false;
        }
        if (A.FilePath.IsEmpty() || B.FilePath.IsEmpty())
        {
            return A.FilePath.IsEmpty() && B.FilePath.IsEmpty();
        }
        return System::Sysutils::SameFileName(A.FilePath, B.FilePath) ||
               System::Sysutils::SameFileName(
                   System::Sysutils::ExtractFileName(A.FilePath),
                   System::Sysutils::ExtractFileName(B.FilePath));
    }

    bool __fastcall TryParseFileParenLine(
        const System::UnicodeString& ARest,
        const System::UnicodeString& AProjectDir,
        System::UnicodeString& AOutFilePath,
        int& AOutLine,
        int& AOutCol,
        System::UnicodeString& AOutMessage)
    {
        // Ищем "<file>(line[, col]): <message>"
        const int colonSpacePos = ARest.Pos(L"): ");
        const int colonPos = (colonSpacePos > 0) ? colonSpacePos : ARest.Pos(L"):");
        if (colonPos <= 1)
        {
            return false;
        }

        int openParen = 0;
        for (int i = colonPos - 1; i >= 1; --i)
        {
            if (ARest[i] == L'(')
            {
                openParen = i;
                break;
            }
        }
        if (openParen <= 1)
        {
            return false;
        }

        const System::UnicodeString inside =
            ARest.SubString(openParen + 1, colonPos - openParen - 1);
        int line = 0;
        int col = 0;
        if (!ParseLineColParen(inside, line, col))
        {
            return false;
        }

        const System::UnicodeString rawFile = ARest.SubString(1, openParen - 1).Trim();
        if (rawFile.IsEmpty())
        {
            return false;
        }

        AOutFilePath = ResolveDiagnosticFilePath(rawFile, AProjectDir);
        AOutLine = line;
        AOutCol = col;
        AOutMessage = ARest.SubString(colonPos + 2, ARest.Length() - colonPos - 1).Trim();
        return true;
    }

    bool __fastcall TryParseColonLine(
        const System::UnicodeString& ALine,
        const System::UnicodeString& AProjectDir,
        System::UnicodeString& AOutFilePath,
        int& AOutLine,
        int& AOutCol,
        System::UnicodeString& AOutMessage)
    {
        // Формат Clang: "D:\Projects\Move.cpp:42:10: error: ..."
        const int len = ALine.Length();
        for (int i = 2; i <= len - 3; ++i)
        {
            if (ALine[i] == L':' && IsAsciiDigit(ALine[i + 1]))
            {
                int j = i + 1;
                while (j <= len && IsAsciiDigit(ALine[j]))
                {
                    ++j;
                }
                int line = 0;
                if (!System::Sysutils::TryStrToInt(ALine.SubString(i + 1, j - i - 1), line) || line <= 0)
                {
                    continue;
                }

                int col = 0;
                int msgStart = 0;
                if (j <= len && ALine[j] == L':')
                {
                    int k = j + 1;
                    if (k <= len && IsAsciiDigit(ALine[k]))
                    {
                        while (k <= len && IsAsciiDigit(ALine[k]))
                        {
                            ++k;
                        }
                        if (k <= len && ALine[k] == L':')
                        {
                            System::Sysutils::TryStrToInt(ALine.SubString(j + 1, k - j - 1), col);
                            msgStart = k + 1;
                        }
                    }
                    else
                    {
                        msgStart = j + 1;
                    }
                }

                if (msgStart > 0 && msgStart <= len)
                {
                    const System::UnicodeString rawFile = ALine.SubString(1, i - 1).Trim();
                    if (!rawFile.IsEmpty() && rawFile.Pos(L" ") == 0)
                    {
                        AOutFilePath = ResolveDiagnosticFilePath(rawFile, AProjectDir);
                        AOutLine = line;
                        AOutCol = col;
                        AOutMessage = ALine.SubString(msgStart, len - msgStart + 1).Trim();
                        return true;
                    }
                }
            }
        }
        return false;
    }

    System::UnicodeString __fastcall StripTrailingMsBuildProjectSuffix(const System::UnicodeString& AMessage)
    {
        // MSBuild добавляет " [D:\Projects\BuildMove.cbproj]" в конец строки
        const int openBracket = AMessage.Pos(L" [");
        if (openBracket > 1)
        {
            const System::UnicodeString tail =
                System::Sysutils::LowerCase(AMessage.SubString(openBracket, AMessage.Length() - openBracket + 1));
            if (tail.Pos(L".cbproj]") > 0 || tail.Pos(L".dproj]") > 0 || tail.Pos(L".vcxproj]") > 0)
            {
                return AMessage.SubString(1, openBracket - 1).Trim();
            }
        }
        return AMessage;
    }
}
//---------------------------------------------------------------------------

TCompilerDiagnostic::TCompilerDiagnostic()
    : Severity(TDiagnosticSeverity::Error)
    , Line(0)
    , Column(0)
{
}
//---------------------------------------------------------------------------

TPendingCodeFix::TPendingCodeFix()
    : StartLine(1)
    , EndLine(1)
{
}
//---------------------------------------------------------------------------

class TFixAtCursorActionBridge : public System::TObject
{
private:
    TCompilerErrorFixer* FOwner;

public:
    __fastcall explicit TFixAtCursorActionBridge(TCompilerErrorFixer* AOwner)
        : System::TObject()
        , FOwner(AOwner)
    {
    }

    void __fastcall DetachOwner()
    {
        FOwner = nullptr;
    }

    void __fastcall HandleUpdate(System::TObject* Sender)
    {
        if (FOwner != nullptr)
        {
            FOwner->OnFixAtCursorUpdate(Sender);
        }
    }

    void __fastcall HandleExecute(System::TObject* Sender)
    {
        if (FOwner != nullptr)
        {
            FOwner->OnFixAtCursorExecute(Sender);
        }
    }
};
//---------------------------------------------------------------------------

__fastcall TCompileNotifierBridge::TCompileNotifierBridge(TCompilerErrorFixer* AOwner)
    : System::TInterfacedObject()
    , FOwner(AOwner)
{
}
//---------------------------------------------------------------------------

__fastcall TCompileNotifierBridge::~TCompileNotifierBridge()
{
    FOwner = nullptr;
}
//---------------------------------------------------------------------------

void __fastcall TCompileNotifierBridge::DetachOwner()
{
    FOwner = nullptr;
}
//---------------------------------------------------------------------------

HRESULT __stdcall TCompileNotifierBridge::QueryInterface(const GUID& IID, void** Obj)
{
    if (Obj == nullptr)
    {
        return E_POINTER;
    }

    *Obj = nullptr;

    if (IsEqualGUID(IID, __uuidof(Toolsapi::IOTACompileNotifier)))
    {
        *Obj = static_cast<Toolsapi::IOTACompileNotifier*>(this);
        AddRef();
        return S_OK;
    }

    if (IsEqualGUID(IID, __uuidof(System::IInterface)))
    {
        *Obj = static_cast<System::IInterface*>(
            static_cast<Toolsapi::IOTACompileNotifier*>(this));
        AddRef();
        return S_OK;
    }

    return System::TInterfacedObject::QueryInterface(IID, Obj);
}
//---------------------------------------------------------------------------

ULONG __stdcall TCompileNotifierBridge::AddRef()
{
    return static_cast<ULONG>(System::TInterfacedObject::_AddRef());
}
//---------------------------------------------------------------------------

ULONG __stdcall TCompileNotifierBridge::Release()
{
    return static_cast<ULONG>(System::TInterfacedObject::_Release());
}
//---------------------------------------------------------------------------

void __fastcall TCompileNotifierBridge::ProjectCompileStarted(
    const Toolsapi::_di_IOTAProject Project,
    Toolsapi::TOTACompileMode Mode)
{
    if (FOwner != nullptr)
    {
        FOwner->HandleProjectCompileStarted(Project, Mode);
    }
}
//---------------------------------------------------------------------------

void __fastcall TCompileNotifierBridge::ProjectCompileFinished(
    const Toolsapi::_di_IOTAProject Project,
    Toolsapi::TOTACompileResult Result)
{
    if (FOwner != nullptr)
    {
        FOwner->HandleProjectCompileFinished(Project, Result);
    }
}
//---------------------------------------------------------------------------

void __fastcall TCompileNotifierBridge::ProjectGroupCompileStarted(Toolsapi::TOTACompileMode /*Mode*/)
{
}
//---------------------------------------------------------------------------

void __fastcall TCompileNotifierBridge::ProjectGroupCompileFinished(Toolsapi::TOTACompileResult /*Result*/)
{
}
//---------------------------------------------------------------------------

TCompilerErrorFixer::TCompilerErrorFixer()
    : FCompileNotifierBridge(nullptr)
    , FCompileNotifierIndex(-1)
    , FEditorActionList(nullptr)
    , FFixAtCursorAction(nullptr)
    , FEditorActionBridge(nullptr)
    , FEditorMenuRegistered(false)
    , FAliveFlag(std::make_shared<std::atomic<bool>>(true))
    , FExternalCompileDepth(0)
{
}
//---------------------------------------------------------------------------

TCompilerErrorFixer::~TCompilerErrorFixer()
{
    Shutdown();
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::Initialize()
{
    RegisterCompileNotifier();
    RegisterEditorLocalMenu();
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::Shutdown()
{
    if (FAliveFlag)
    {
        FAliveFlag->store(false);
    }
    if (FCaptureCancelFlag)
    {
        FCaptureCancelFlag->store(true);
    }

    UnregisterEditorLocalMenu();
    UnregisterCompileNotifier();

    FOnDiagnosticsChanged = nullptr;
    FOnFixAtCursorRequested = nullptr;
    FOnLogCallback = nullptr;
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::RegisterCompileNotifier()
{
    if (!Toolsapi::BorlandIDEServices || FCompileNotifierIndex != -1)
    {
        return;
    }

    Toolsapi::_di_IOTACompileServices compileServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::IOTACompileServices),
            reinterpret_cast<void**>(&compileServices)) != S_OK ||
        !compileServices)
    {
        return;
    }

    FCompileNotifierBridge = new TCompileNotifierBridge(this);
    if (FCompileNotifierBridge->QueryInterface(
            __uuidof(Toolsapi::IOTACompileNotifier),
            reinterpret_cast<void**>(&FCompileNotifierIntf)) == S_OK &&
        FCompileNotifierIntf)
    {
        FCompileNotifierIndex = compileServices->AddNotifier(FCompileNotifierIntf);
    }
    else
    {
        delete FCompileNotifierBridge;
        FCompileNotifierBridge = nullptr;
    }
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::UnregisterCompileNotifier()
{
    if (FCompileNotifierBridge != nullptr)
    {
        FCompileNotifierBridge->DetachOwner();
    }

    if (FCompileNotifierIndex != -1 && Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTACompileServices compileServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTACompileServices),
                reinterpret_cast<void**>(&compileServices)) == S_OK &&
            compileServices)
        {
            compileServices->RemoveNotifier(FCompileNotifierIndex);
        }
    }

    FCompileNotifierIndex = -1;
    FCompileNotifierIntf = nullptr;
    FCompileNotifierBridge = nullptr;
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::RegisterEditorLocalMenu()
{
    if (!Toolsapi::BorlandIDEServices || FEditorMenuRegistered)
    {
        return;
    }

    Toolsapi::_di_IOTAEditorServices editorServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::IOTAEditorServices),
            reinterpret_cast<void**>(&editorServices)) != S_OK ||
        !editorServices)
    {
        return;
    }

    Toolsapi::_di_INTAEditorLocalMenu localMenu = editorServices->GetEditorLocalMenu();
    if (!localMenu)
    {
        return;
    }

    FEditorActionBridge = new TFixAtCursorActionBridge(this);
    FEditorActionList = new Vcl::Actnlist::TActionList(nullptr);
    FFixAtCursorAction = new Vcl::Actnlist::TAction(FEditorActionList);
    FFixAtCursorAction->ActionList = FEditorActionList;
    FFixAtCursorAction->Name = L"CppAgentFixAtCursorAction";
    FFixAtCursorAction->Caption = L"AI: Fix Error/Warning at Cursor";
    FFixAtCursorAction->Category = L"C++ AI Agent";
    FFixAtCursorAction->OnUpdate = FEditorActionBridge->HandleUpdate;
    FFixAtCursorAction->OnExecute = FEditorActionBridge->HandleExecute;

    localMenu->RegisterActionList(FEditorActionList, kEditorLocalMenuCategory, L"");
    FEditorMenuRegistered = true;
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::UnregisterEditorLocalMenu()
{
    if (FEditorMenuRegistered && Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAEditorServices editorServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAEditorServices),
                reinterpret_cast<void**>(&editorServices)) == S_OK &&
            editorServices)
        {
            if (Toolsapi::_di_INTAEditorLocalMenu localMenu = editorServices->GetEditorLocalMenu())
            {
                localMenu->UnregisterActionList(kEditorLocalMenuCategory);
            }
        }
    }
    FEditorMenuRegistered = false;

    if (FFixAtCursorAction != nullptr)
    {
        FFixAtCursorAction->OnUpdate = nullptr;
        FFixAtCursorAction->OnExecute = nullptr;
        FFixAtCursorAction->ActionList = nullptr;
        delete FFixAtCursorAction;
        FFixAtCursorAction = nullptr;
    }

    if (FEditorActionList != nullptr)
    {
        delete FEditorActionList;
        FEditorActionList = nullptr;
    }

    if (FEditorActionBridge != nullptr)
    {
        FEditorActionBridge->DetachOwner();
        delete FEditorActionBridge;
        FEditorActionBridge = nullptr;
    }
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::OnFixAtCursorUpdate(System::TObject* Sender)
{
    if (Vcl::Actnlist::TAction* act = dynamic_cast<Vcl::Actnlist::TAction*>(Sender))
    {
        act->Enabled = (TEditorHelper::GetActiveEditView() ? true : false);
    }
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::OnFixAtCursorExecute(System::TObject* /*Sender*/)
{
    if (FOnFixAtCursorRequested)
    {
        FOnFixAtCursorRequested();
    }
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::BeginExternalCompile()
{
    ++FExternalCompileDepth;
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::EndExternalCompile()
{
    if (FExternalCompileDepth > 0)
    {
        --FExternalCompileDepth;
    }
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::HandleProjectCompileStarted(
    const Toolsapi::_di_IOTAProject& /*AProject*/,
    Toolsapi::TOTACompileMode /*AMode*/)
{
    if (FCaptureCancelFlag)
    {
        FCaptureCancelFlag->store(true);
    }
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::HandleProjectCompileFinished(
    const Toolsapi::_di_IOTAProject& AProject,
    Toolsapi::TOTACompileResult AResult)
{
    if (FExternalCompileDepth > 0)
    {
        return;
    }

    if (AResult == Toolsapi::TOTACompileResult::crOTABackground)
    {
        return;
    }

    const std::vector<TCompilerDiagnostic> moduleErrors = CollectModuleErrors();
    SetDiagnostics(moduleErrors);

    if (!AProject)
    {
        return;
    }

    const System::UnicodeString projectPath = AProject->GetFileName();
    const System::UnicodeString projectDir = System::Sysutils::ExtractFileDir(projectPath);
    const System::UnicodeString configName = AProject->GetConfiguration();
    const System::UnicodeString platformName = AProject->GetPlatform();

    if (AResult == Toolsapi::TOTACompileResult::crOTASucceeded)
    {
        return;
    }

    // При ошибке сборки в IDE запускаем асинхронный захват диагностики Clang Win64/Win64x через MSBuild
    if (FCaptureCancelFlag)
    {
        FCaptureCancelFlag->store(true);
    }
    std::shared_ptr<std::atomic<bool>> cancelFlag = std::make_shared<std::atomic<bool>>(false);
    FCaptureCancelFlag = cancelFlag;
    std::shared_ptr<std::atomic<bool>> aliveFlag = FAliveFlag;

    EmitLog(L"[Compiler] Build failed; capturing diagnostics via MSBuild...");

    System::Threading::TTask::Run(
        [this, projectPath, projectDir, configName, platformName,
         moduleErrors, cancelFlag, aliveFlag]() {
            bool msbuildRan = false;
            int exitCode = 1;
            const System::UnicodeString outputText = RunMsBuildDiagnosticCapture(
                projectPath,
                configName,
                platformName,
                cancelFlag,
                msbuildRan,
                exitCode);

            if ((cancelFlag && cancelFlag->load()) || (aliveFlag && !aliveFlag->load()))
            {
                return;
            }

            const std::vector<TCompilerDiagnostic> parsed =
                ParseDiagnosticsFromText(outputText, projectDir);
            std::vector<TCompilerDiagnostic> merged =
                MergeDiagnostics(parsed, moduleErrors);

            if (merged.empty() && !outputText.Trim().IsEmpty())
            {
                TCompilerDiagnostic fallbackDiag;
                fallbackDiag.Severity = TDiagnosticSeverity::Error;
                fallbackDiag.Tool = msbuildRan ? L"msbuild" : L"compiler";
                fallbackDiag.Message = outputText.Trim().SubString(1, 500);
                fallbackDiag.RawLine = fallbackDiag.Message;
                merged.push_back(fallbackDiag);
            }

            System::Classes::TThread::Queue(
                nullptr,
                [this, aliveFlag, cancelFlag, merged, outputText]() {
                    if (aliveFlag && !aliveFlag->load()) return;
                    if (cancelFlag && cancelFlag->load()) return;

                    SetDiagnostics(merged);
                    if (HasDiagnostics())
                    {
                        TCompilerDiagnostic primary;
                        const System::UnicodeString firstLine =
                            GetPrimaryDiagnostic(primary)
                                ? (L" -> " + FormatDiagnosticLine(primary))
                                : System::UnicodeString();
                        EmitLog(
                            L"[Compiler] Captured " + GetSummaryBadgeText() + firstLine +
                            L" (use 'Fix Build' or right-click code -> 'AI: Fix Error/Warning at Cursor').");
                    }
                    else if (!outputText.Trim().IsEmpty())
                    {
                        EmitLog(L"[Compiler] Build failed; raw output captured for inspection.");
                    }
                });
        });
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::SetOnDiagnosticsChanged(std::function<void()> ACallback)
{
    FOnDiagnosticsChanged = ACallback;
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::SetOnFixAtCursorRequested(std::function<void()> ACallback)
{
    FOnFixAtCursorRequested = ACallback;
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::SetOnLogCallback(
    std::function<void(const System::UnicodeString& Text)> ACallback)
{
    FOnLogCallback = ACallback;
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::NotifyDiagnosticsChanged()
{
    if (FOnDiagnosticsChanged)
    {
        FOnDiagnosticsChanged();
    }
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::EmitLog(const System::UnicodeString& AText)
{
    if (FOnLogCallback)
    {
        FOnLogCallback(AText);
    }
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::SetDiagnostics(const std::vector<TCompilerDiagnostic>& ADiagnostics)
{
    FLastDiagnostics = ADiagnostics;
    NotifyDiagnosticsChanged();
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::ClearDiagnostics()
{
    FLastDiagnostics.clear();
    NotifyDiagnosticsChanged();
}
//---------------------------------------------------------------------------

void __fastcall TCompilerErrorFixer::MarkFileEdited(const System::UnicodeString& /*AFilePath*/)
{
    // Оставляем кнопку активной, пока пользователь не пересоберёт проект или пока есть другие ошибки,
    // но обновляем UI-индикатор
    NotifyDiagnosticsChanged();
}
//---------------------------------------------------------------------------

bool __fastcall TCompilerErrorFixer::HasDiagnostics() const
{
    for (const TCompilerDiagnostic& d : FLastDiagnostics)
    {
        if (d.Severity != TDiagnosticSeverity::Hint)
        {
            return true;
        }
    }
    return false;
}
//---------------------------------------------------------------------------

int __fastcall TCompilerErrorFixer::GetErrorCount() const
{
    int count = 0;
    for (const TCompilerDiagnostic& d : FLastDiagnostics)
    {
        if (d.Severity == TDiagnosticSeverity::Error ||
            d.Severity == TDiagnosticSeverity::Fatal)
        {
            ++count;
        }
    }
    return count;
}
//---------------------------------------------------------------------------

int __fastcall TCompilerErrorFixer::GetWarningCount() const
{
    int count = 0;
    for (const TCompilerDiagnostic& d : FLastDiagnostics)
    {
        if (d.Severity == TDiagnosticSeverity::Warning)
        {
            ++count;
        }
    }
    return count;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TCompilerErrorFixer::GetSummaryBadgeText() const
{
    const int errs = GetErrorCount();
    const int warns = GetWarningCount();
    if (errs == 0 && warns == 0)
    {
        return L"No build errors";
    }
    return L"Build: " + System::Sysutils::IntToStr(errs) + L" error(s), " +
           System::Sysutils::IntToStr(warns) + L" warning(s)";
}
//---------------------------------------------------------------------------

std::vector<TCompilerDiagnostic> __fastcall TCompilerErrorFixer::GetDiagnostics() const
{
    return FLastDiagnostics;
}
//---------------------------------------------------------------------------

bool __fastcall TCompilerErrorFixer::GetPrimaryDiagnostic(TCompilerDiagnostic& AOutDiag) const
{
    if (FLastDiagnostics.empty())
    {
        return false;
    }

    size_t bestIdx = 0;
    int bestScore = -1;

    for (size_t i = 0; i < FLastDiagnostics.size(); ++i)
    {
        const TCompilerDiagnostic& d = FLastDiagnostics[i];
        int score = SeverityRank(d.Severity) * 10;
        if (!d.FilePath.IsEmpty() && d.Line > 0)
        {
            score += 2;
        }
        if (score > bestScore)
        {
            bestScore = score;
            bestIdx = i;
        }
    }

    if (FLastDiagnostics[bestIdx].Severity == TDiagnosticSeverity::Hint)
    {
        return false;
    }

    AOutDiag = FLastDiagnostics[bestIdx];
    return true;
}
//---------------------------------------------------------------------------

bool __fastcall TCompilerErrorFixer::FindDiagnosticNearCursor(
    const System::UnicodeString& AFilePath,
    int ACursorLine,
    TCompilerDiagnostic& AOutDiag) const
{
    if (AFilePath.Trim().IsEmpty())
    {
        return false;
    }

    const System::UnicodeString targetName = System::Sysutils::ExtractFileName(AFilePath);
    std::vector<TCompilerDiagnostic> pool = FLastDiagnostics;
    const std::vector<TCompilerDiagnostic> liveModule = CollectModuleErrors();
    pool = MergeDiagnostics(pool, liveModule);

    bool found = false;
    int bestDistance = 999999;
    int bestRank = -1;

    for (const TCompilerDiagnostic& d : pool)
    {
        if (d.FilePath.Trim().IsEmpty())
        {
            continue;
        }

        const bool fileMatches =
            System::Sysutils::SameFileName(d.FilePath, AFilePath) ||
            System::Sysutils::SameFileName(
                System::Sysutils::ExtractFileName(d.FilePath), targetName);
        if (!fileMatches)
        {
            continue;
        }

        const int dist = (d.Line > 0) ? std::abs(d.Line - ACursorLine) : 50000;
        const int rank = SeverityRank(d.Severity);

        if (!found || dist < bestDistance || (dist == bestDistance && rank > bestRank))
        {
            found = true;
            bestDistance = dist;
            bestRank = rank;
            AOutDiag = d;
        }
    }

    return found;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TCompilerErrorFixer::FormatDiagnosticsSummary(int AMaxItems) const
{
    System::UnicodeString result;
    int count = 0;
    for (const TCompilerDiagnostic& d : FLastDiagnostics)
    {
        if (d.Severity == TDiagnosticSeverity::Hint)
        {
            continue;
        }
        if (count >= AMaxItems)
        {
            result += L"\r\n... (" +
                      System::Sysutils::IntToStr(static_cast<int>(FLastDiagnostics.size()) - count) +
                      L" more)";
            break;
        }
        if (!result.IsEmpty())
        {
            result += L"\r\n";
        }
        result += FormatDiagnosticLine(d);
        ++count;
    }
    return result;
}
//---------------------------------------------------------------------------

bool __fastcall TCompilerErrorFixer::IsHeaderFilePath(const System::UnicodeString& AFilePath)
{
    const System::UnicodeString ext =
        System::Sysutils::LowerCase(System::Sysutils::ExtractFileExt(AFilePath));
    return ext == L".h" || ext == L".hpp" || ext == L".hxx" || ext == L".hh" || ext == L".inl";
}
//---------------------------------------------------------------------------

bool __fastcall TCompilerErrorFixer::RequiresAutonomousAgent(
    const TCompilerDiagnostic& APrimary,
    const std::vector<TCompilerDiagnostic>& AAll)
{
    if (IsHeaderFilePath(APrimary.FilePath))
    {
        return true;
    }

    const System::UnicodeString lowerTool = System::Sysutils::LowerCase(APrimary.Tool);
    if (lowerTool.Pos(L"ilink") > 0 || lowerTool.Pos(L"linker") > 0)
    {
        return true;
    }

    const System::UnicodeString lowerMsg = System::Sysutils::LowerCase(APrimary.Message);
    if (lowerMsg.Pos(L"#include") > 0 ||
        lowerMsg.Pos(L".h'") > 0 ||
        lowerMsg.Pos(L".hpp'") > 0 ||
        lowerMsg.Pos(L".dcu'") > 0 ||
        lowerMsg.Pos(L".pas'") > 0 ||
        lowerMsg.Pos(L"uses") > 0 ||
        lowerMsg.Pos(L"file not found") > 0 ||
        lowerMsg.Pos(L"unresolved external") > 0)
    {
        return true;
    }

    System::UnicodeString firstFile = APrimary.FilePath;
    for (const TCompilerDiagnostic& d : AAll)
    {
        if (d.Severity == TDiagnosticSeverity::Hint)
        {
            continue;
        }
        if (IsHeaderFilePath(d.FilePath))
        {
            return true;
        }
        if (!firstFile.IsEmpty() && !d.FilePath.IsEmpty() &&
            !System::Sysutils::SameFileName(firstFile, d.FilePath))
        {
            return true;
        }
    }

    return false;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TCompilerErrorFixer::SeverityToString(TDiagnosticSeverity ASeverity)
{
    switch (ASeverity)
    {
        case TDiagnosticSeverity::Fatal: return L"Fatal Error";
        case TDiagnosticSeverity::Error: return L"Error";
        case TDiagnosticSeverity::Warning: return L"Warning";
        case TDiagnosticSeverity::Hint:
        default:
            return L"Hint";
    }
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TCompilerErrorFixer::FormatDiagnosticLine(const TCompilerDiagnostic& ADiag)
{
    System::UnicodeString prefix = L"[";
    if (!ADiag.Tool.IsEmpty())
    {
        prefix += ADiag.Tool + L" ";
    }
    prefix += SeverityToString(ADiag.Severity) + L"] ";

    System::UnicodeString loc;
    if (!ADiag.FilePath.IsEmpty())
    {
        loc = System::Sysutils::ExtractFileName(ADiag.FilePath);
        if (ADiag.Line > 0)
        {
            loc += L"(" + System::Sysutils::IntToStr(ADiag.Line);
            if (ADiag.Column > 0)
            {
                loc += L"," + System::Sysutils::IntToStr(ADiag.Column);
            }
            loc += L")";
        }
        loc += L": ";
    }

    return prefix + loc + ADiag.Message;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TCompilerErrorFixer::BuildSingleFileFixPrompt(
    const TCompilerDiagnostic& ADiag,
    const System::UnicodeString& AFilePath,
    int AFocusLine,
    int AStartLine,
    int AEndLine,
    const System::UnicodeString& ANumberedWindow)
{
    const System::UnicodeString ext =
        System::Sysutils::LowerCase(System::Sysutils::ExtractFileExt(AFilePath));
    const System::UnicodeString fenceLang =
        (ext == L".pas" || ext == L".dpr" || ext == L".dpk" || ext == L".inc" || ext == L".lpr")
            ? L"pascal"
            : L"cpp";

    return
        L"File: " + AFilePath + L"\r\n"
        L"Focus line: " + System::Sysutils::IntToStr(AFocusLine) + L"\r\n"
        L"Diagnostic: " + FormatDiagnosticLine(ADiag) + L"\r\n\r\n"
        L"Code slice (lines " + System::Sysutils::IntToStr(AStartLine) +
        L".." + System::Sysutils::IntToStr(AEndLine) + L"):\r\n"
        L"```" + fenceLang + L"\r\n" + ANumberedWindow + L"\r\n```\r\n\r\n"
        L"Instructions:\r\n"
        L"1. Explain the fix concisely.\r\n"
        L"2. Return ONE ```" + fenceLang + L"``` fenced block containing the complete updated replacement for lines " +
        System::Sysutils::IntToStr(AStartLine) + L".." + System::Sysutils::IntToStr(AEndLine) +
        L" ONLY (do NOT include line numbers like '   12 | ').";
}
//---------------------------------------------------------------------------

bool __fastcall TCompilerErrorFixer::TryExtractCodeFixFromReply(
    const System::UnicodeString& AReply,
    System::UnicodeString& AOutCode)
{
    AOutCode = L"";
    const System::UnicodeString trimmed = AReply.Trim();
    if (trimmed.IsEmpty())
    {
        return false;
    }

    // Ищем последний или основной fenced code block (```cpp ... ```)
    const std::wstring text(trimmed.c_str(), static_cast<size_t>(trimmed.Length()));
    size_t bestStart = std::wstring::npos;
    size_t bestEnd = std::wstring::npos;
    size_t searchFrom = 0;

    while (searchFrom < text.size())
    {
        const size_t fencePos = text.find(L"```", searchFrom);
        if (fencePos == std::wstring::npos)
        {
            break;
        }

        size_t lineEnd = fencePos + 3;
        while (lineEnd < text.size() && text[lineEnd] != L'\n')
        {
            ++lineEnd;
        }
        const size_t codeStart = (lineEnd < text.size()) ? (lineEnd + 1) : text.size();
        const size_t closePos = text.find(L"```", codeStart);
        if (closePos == std::wstring::npos)
        {
            break;
        }

        bestStart = codeStart;
        bestEnd = closePos;
        searchFrom = closePos + 3;
    }

    if (bestStart == std::wstring::npos || bestEnd == std::wstring::npos || bestEnd <= bestStart)
    {
        return false;
    }

    const System::UnicodeString extracted(
        text.c_str() + bestStart,
        static_cast<int>(bestEnd - bestStart));
    AOutCode = TAgentLLMClient::StripMarkdownCodeFences(extracted);
    return !AOutCode.Trim().IsEmpty();
}
//---------------------------------------------------------------------------

std::vector<TCompilerDiagnostic> __fastcall TCompilerErrorFixer::CollectModuleErrors()
{
    std::vector<TCompilerDiagnostic> result;
    if (!Toolsapi::BorlandIDEServices)
    {
        return result;
    }

    Toolsapi::_di_IOTAModuleServices moduleServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::IOTAModuleServices),
            reinterpret_cast<void**>(&moduleServices)) != S_OK ||
        !moduleServices)
    {
        return result;
    }

    const int modCount = moduleServices->GetModuleCount();
    for (int i = 0; i < modCount; ++i)
    {
        if (Toolsapi::_di_IOTAModule mod = moduleServices->GetModule(i))
        {
            Toolsapi::_di_IOTAModuleErrors modErrors;
            if (mod->QueryInterface(
                    __uuidof(Toolsapi::IOTAModuleErrors),
                    reinterpret_cast<void**>(&modErrors)) == S_OK &&
                modErrors)
            {
                const Toolsapi::TOTAErrors errs = modErrors->GetErrors(L"");
                for (int j = 0; j < errs.Length; ++j)
                {
                    const System::UnicodeString text = errs[j].Text.Trim();
                    if (text.IsEmpty())
                    {
                        continue;
                    }

                    TCompilerDiagnostic item;
                    item.Tool = L"ide";
                    item.FilePath = mod->GetFileName();
                    item.Line = errs[j].Start.Line;
                    item.Column = errs[j].Start.CharIndex;
                    item.Message = text;
                    item.RawLine = text;

                    if (errs[j].Severity >= 3)
                    {
                        item.Severity = TDiagnosticSeverity::Fatal;
                    }
                    else if (errs[j].Severity == 2)
                    {
                        item.Severity = TDiagnosticSeverity::Error;
                    }
                    else if (errs[j].Severity == 1)
                    {
                        item.Severity = TDiagnosticSeverity::Warning;
                    }
                    else
                    {
                        item.Severity = TDiagnosticSeverity::Hint;
                    }

                    result.push_back(item);
                }
            }
        }
    }

    return result;
}
//---------------------------------------------------------------------------

std::vector<TCompilerDiagnostic> __fastcall TCompilerErrorFixer::ParseDiagnosticsFromText(
    const System::UnicodeString& AText,
    const System::UnicodeString& AProjectDir)
{
    std::vector<TCompilerDiagnostic> diagnostics;
    if (AText.Trim().IsEmpty())
    {
        return diagnostics;
    }

    std::unique_ptr<System::Classes::TStringList> lines(new System::Classes::TStringList());
    lines->Text = AText;

    for (int i = 0; i < lines->Count; ++i)
    {
        const System::UnicodeString rawLine = lines->Strings[i].Trim();
        if (rawLine.IsEmpty())
        {
            continue;
        }

        const System::UnicodeString cleanLine = StripTrailingMsBuildProjectSuffix(rawLine);
        const System::UnicodeString lower = System::Sysutils::LowerCase(cleanLine);

        // Пропускаем сводку MSBuild вида "1 Error(s)" / "0 Warning(s)"
        if (lower.Pos(L"error(s)") > 0 || lower.Pos(L"warning(s)") > 0)
        {
            continue;
        }

        TCompilerDiagnostic diag;
        diag.RawLine = rawLine;

        // 1. Формат RAD Studio: "[bcc64 Error] File(Line,Col): Message" или "[ilink64 Error] ..."
        if (cleanLine.Length() > 2 && cleanLine[1] == L'[')
        {
            const int closeBracket = cleanLine.Pos(L"]");
            if (closeBracket > 2)
            {
                const System::UnicodeString header =
                    cleanLine.SubString(2, closeBracket - 2).Trim();
                const System::UnicodeString lowerHeader = System::Sysutils::LowerCase(header);
                diag.Severity = ClassifySeverityText(lowerHeader);

                const int spPos = header.Pos(L" ");
                diag.Tool = (spPos > 1) ? header.SubString(1, spPos - 1).Trim() : header;

                const System::UnicodeString rest =
                    cleanLine.SubString(closeBracket + 1, cleanLine.Length() - closeBracket).Trim();

                System::UnicodeString filePath;
                int line = 0;
                int col = 0;
                System::UnicodeString msg;
                if (TryParseFileParenLine(rest, AProjectDir, filePath, line, col, msg))
                {
                    diag.FilePath = filePath;
                    diag.Line = line;
                    diag.Column = col;
                    diag.Message = msg;
                }
                else
                {
                    diag.Message = rest;
                }

                if (!diag.Message.IsEmpty())
                {
                    diagnostics.push_back(diag);
                }
                continue;
            }
        }

        // 2. Формат Clang / MSBuild:
        //    "File(Line,Col): error: msg", "File(Line): fatal error C1083: msg", "File:Line:Col: error: msg"
        const bool looksDiagnostic =
            lower.Pos(L"error:") > 0 ||
            lower.Pos(L"fatal error:") > 0 ||
            lower.Pos(L"warning:") > 0 ||
            lower.Pos(L": error ") > 0 ||
            lower.Pos(L": fatal ") > 0 ||
            lower.Pos(L": warning ") > 0 ||
            lower.Pos(L"): error ") > 0 ||
            lower.Pos(L"): fatal ") > 0 ||
            lower.Pos(L"): warning ") > 0;
        if (!looksDiagnostic)
        {
            continue;
        }

        System::UnicodeString filePath;
        int line = 0;
        int col = 0;
        System::UnicodeString msg;
        if (TryParseFileParenLine(cleanLine, AProjectDir, filePath, line, col, msg) ||
            TryParseColonLine(cleanLine, AProjectDir, filePath, line, col, msg))
        {
            diag.Tool = L"clang";
            diag.FilePath = filePath;
            diag.Line = line;
            diag.Column = col;
            diag.Message = msg;
            diag.Severity = ClassifySeverityText(System::Sysutils::LowerCase(msg));
            if (!diag.Message.IsEmpty())
            {
                diagnostics.push_back(diag);
            }
        }
        else
        {
            diag.Tool = L"msbuild";
            diag.Severity = ClassifySeverityText(lower);
            diag.Message = cleanLine;
            diagnostics.push_back(diag);
        }
    }

    return MergeDiagnostics(diagnostics, std::vector<TCompilerDiagnostic>{});
}
//---------------------------------------------------------------------------

std::vector<TCompilerDiagnostic> __fastcall TCompilerErrorFixer::MergeDiagnostics(
    const std::vector<TCompilerDiagnostic>& APrimary,
    const std::vector<TCompilerDiagnostic>& ASecondary)
{
    std::vector<TCompilerDiagnostic> merged;

    auto appendUnique = [&merged](const TCompilerDiagnostic& item) {
        if (item.Message.Trim().IsEmpty())
        {
            return;
        }
        for (const TCompilerDiagnostic& existing : merged)
        {
            if (AreSameDiagnostic(existing, item))
            {
                return;
            }
        }
        merged.push_back(item);
    };

    for (const TCompilerDiagnostic& d : APrimary)
    {
        appendUnique(d);
    }
    for (const TCompilerDiagnostic& d : ASecondary)
    {
        appendUnique(d);
    }

    return merged;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TCompilerErrorFixer::RunMsBuildDiagnosticCapture(
    const System::UnicodeString& AProjectPath,
    const System::UnicodeString& AConfigName,
    const System::UnicodeString& APlatformName,
    const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
    bool& AOutRanSuccessfully,
    int& AOutExitCode)
{
    AOutRanSuccessfully = false;
    AOutExitCode = -1;

    const System::UnicodeString rsvarsPath = LocateRsVarsBat();
    if (rsvarsPath.IsEmpty())
    {
        return L"Could not locate RAD Studio rsvars.bat for MSBuild diagnostic capture.";
    }

    const System::UnicodeString cfg =
        AConfigName.IsEmpty() ? System::UnicodeString(L"Debug") : AConfigName;
    const System::UnicodeString plat =
        APlatformName.IsEmpty() ? System::UnicodeString(L"Win64") : APlatformName;
    const System::UnicodeString projectDir =
        System::Sysutils::ExcludeTrailingPathDelimiter(
            System::Sysutils::ExtractFileDir(AProjectPath));

    // Важно: cmd.exe /s /c корректно снимает только внешнюю пару кавычек при наличии >2 кавычек и &&
    const System::UnicodeString cmdLine =
        L"cmd.exe /s /c \"call \"" + rsvarsPath + L"\" >nul 2>&1 && msbuild \"" +
        AProjectPath + L"\" /t:Make /p:Config=" + cfg +
        L";Platform=" + plat + L" /nologo /clp:NoSummary\"";

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(SECURITY_ATTRIBUTES);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = nullptr;

    HANDLE hReadPipe = nullptr;
    HANDLE hWritePipe = nullptr;
    if (!CreatePipe(&hReadPipe, &hWritePipe, &sa, 0))
    {
        return L"CreatePipe failed for MSBuild capture.";
    }

    SetHandleInformation(hReadPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(STARTUPINFOW);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWritePipe;
    si.hStdError = hWritePipe;

    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd(cmdLine.c_str(), static_cast<size_t>(cmdLine.Length()));
    mutableCmd.push_back(L'\0');

    const wchar_t* workDirPtr = projectDir.IsEmpty() ? nullptr : projectDir.c_str();

    const BOOL started = CreateProcessW(
        nullptr,
        &mutableCmd[0],
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        workDirPtr,
        &si,
        &pi);

    CloseHandle(hWritePipe);
    hWritePipe = nullptr;

    if (!started)
    {
        CloseHandle(hReadPipe);
        return L"CreateProcessW failed to start MSBuild.";
    }

    std::string rawOutput;
    char buffer[4096];
    DWORD bytesRead = 0;

    while (true)
    {
        if (ACancelFlag && ACancelFlag->load())
        {
            TerminateProcess(pi.hProcess, 1);
            break;
        }

        if (!ReadFile(hReadPipe, buffer, sizeof(buffer), &bytesRead, nullptr) || bytesRead == 0)
        {
            break;
        }

        rawOutput.append(buffer, static_cast<size_t>(bytesRead));
        if (rawOutput.size() > 512 * 1024)
        {
            break;
        }
    }

    CloseHandle(hReadPipe);
    WaitForSingleObject(pi.hProcess, 5000);

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    AOutExitCode = static_cast<int>(exitCode);
    AOutRanSuccessfully = true;

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    const System::UnicodeString fullText = DecodeProcessOutputBytes(rawOutput);
    std::unique_ptr<System::Classes::TStringList> lines(new System::Classes::TStringList());
    lines->Text = fullText;

    System::UnicodeString diagText;
    for (int i = 0; i < lines->Count; ++i)
    {
        const System::UnicodeString line = lines->Strings[i].Trim();
        if (line.IsEmpty())
        {
            continue;
        }

        const System::UnicodeString lower = System::Sysutils::LowerCase(line);
        if (lower.Pos(L"error") > 0 ||
            lower.Pos(L"warning") > 0 ||
            lower.Pos(L"fatal") > 0 ||
            lower.Pos(L"[bcc64") > 0 ||
            lower.Pos(L"[ilink64") > 0 ||
            lower.Pos(L"[dcc32") > 0 ||
            lower.Pos(L"[dcc64") > 0)
        {
            if (!diagText.IsEmpty())
            {
                diagText += L"\r\n";
            }
            diagText += line;
        }
    }

    if (diagText.IsEmpty())
    {
        const int startIdx = std::max(0, lines->Count - 40);
        for (int i = startIdx; i < lines->Count; ++i)
        {
            const System::UnicodeString line = lines->Strings[i].Trim();
            if (!line.IsEmpty())
            {
                if (!diagText.IsEmpty()) diagText += L"\r\n";
                diagText += line;
            }
        }
    }

    const int kMaxDiagChars = 8000;
    if (diagText.Length() > kMaxDiagChars)
    {
        diagText = diagText.SubString(1, kMaxDiagChars) + L"\r\n... [truncated]";
    }

    return diagText;
}
//---------------------------------------------------------------------------
