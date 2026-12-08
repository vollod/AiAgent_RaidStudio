//---------------------------------------------------------------------------
#ifndef CompilerErrorFixerH
#define CompilerErrorFixerH
//---------------------------------------------------------------------------
#include <System.Classes.hpp>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#include <ToolsAPI.hpp>
#pragma clang diagnostic pop
#include <Vcl.ActnList.hpp>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>
//---------------------------------------------------------------------------

enum class TDiagnosticSeverity
{
    Hint,
    Warning,
    Error,
    Fatal
};

struct TCompilerDiagnostic
{
    TDiagnosticSeverity Severity;
    System::UnicodeString Tool;
    System::UnicodeString FilePath;
    int Line;
    int Column;
    System::UnicodeString Message;
    System::UnicodeString RawLine;

    TCompilerDiagnostic();
};

struct TPendingCodeFix
{
    System::UnicodeString FilePath;
    int StartLine;
    int EndLine;
    System::UnicodeString OriginalFragment;
    System::UnicodeString NewFragment;
    System::UnicodeString DiagnosticSummary;

    TPendingCodeFix();
};

class TCompilerErrorFixer;
class TFixAtCursorActionBridge;

class TCompileNotifierBridge
    : public System::TInterfacedObject
    , public Toolsapi::IOTACompileNotifier
{
private:
    TCompilerErrorFixer* FOwner;

public:
    __fastcall explicit TCompileNotifierBridge(TCompilerErrorFixer* AOwner);
    __fastcall virtual ~TCompileNotifierBridge();

    void __fastcall DetachOwner();

    // System::IInterface
    virtual HRESULT __stdcall QueryInterface(const GUID& IID, void** Obj) override;
    virtual ULONG __stdcall AddRef() override;
    virtual ULONG __stdcall Release() override;

    // Toolsapi::IOTACompileNotifier
    virtual void __fastcall ProjectCompileStarted(const Toolsapi::_di_IOTAProject Project,
                                                    Toolsapi::TOTACompileMode Mode) override;
    virtual void __fastcall ProjectCompileFinished(const Toolsapi::_di_IOTAProject Project,
                                                     Toolsapi::TOTACompileResult Result) override;
    virtual void __fastcall ProjectGroupCompileStarted(Toolsapi::TOTACompileMode Mode) override;
    virtual void __fastcall ProjectGroupCompileFinished(Toolsapi::TOTACompileResult Result) override;
};

class TCompilerErrorFixer
{
private:
    TCompileNotifierBridge* FCompileNotifierBridge;
    Toolsapi::_di_IOTACompileNotifier FCompileNotifierIntf;
    int FCompileNotifierIndex;

    Vcl::Actnlist::TActionList* FEditorActionList;
    Vcl::Actnlist::TAction* FFixAtCursorAction;
    TFixAtCursorActionBridge* FEditorActionBridge;
    bool FEditorMenuRegistered;

    std::vector<TCompilerDiagnostic> FLastDiagnostics;
    std::shared_ptr<std::atomic<bool>> FAliveFlag;
    std::shared_ptr<std::atomic<bool>> FCaptureCancelFlag;
    int FExternalCompileDepth;

    std::function<void()> FOnDiagnosticsChanged;
    std::function<void()> FOnFixAtCursorRequested;
    std::function<void(const System::UnicodeString& Text)> FOnLogCallback;

    void __fastcall RegisterCompileNotifier();
    void __fastcall UnregisterCompileNotifier();
    void __fastcall RegisterEditorLocalMenu();
    void __fastcall UnregisterEditorLocalMenu();
    void __fastcall NotifyDiagnosticsChanged();
    void __fastcall EmitLog(const System::UnicodeString& AText);

public:
    void __fastcall OnFixAtCursorUpdate(System::TObject* Sender);
    void __fastcall OnFixAtCursorExecute(System::TObject* Sender);

    TCompilerErrorFixer();
    ~TCompilerErrorFixer();

    void __fastcall Initialize();
    void __fastcall Shutdown();

    void __fastcall BeginExternalCompile();
    void __fastcall EndExternalCompile();
    void __fastcall HandleProjectCompileStarted(const Toolsapi::_di_IOTAProject& AProject,
                                                Toolsapi::TOTACompileMode AMode);
    void __fastcall HandleProjectCompileFinished(const Toolsapi::_di_IOTAProject& AProject,
                                                 Toolsapi::TOTACompileResult AResult);

    void __fastcall SetOnDiagnosticsChanged(std::function<void()> ACallback);
    void __fastcall SetOnFixAtCursorRequested(std::function<void()> ACallback);
    void __fastcall SetOnLogCallback(std::function<void(const System::UnicodeString& Text)> ACallback);

    void __fastcall SetDiagnostics(const std::vector<TCompilerDiagnostic>& ADiagnostics);
    void __fastcall ClearDiagnostics();
    void __fastcall MarkFileEdited(const System::UnicodeString& AFilePath);

    bool __fastcall HasDiagnostics() const;
    int __fastcall GetErrorCount() const;
    int __fastcall GetWarningCount() const;
    System::UnicodeString __fastcall GetSummaryBadgeText() const;
    std::vector<TCompilerDiagnostic> __fastcall GetDiagnostics() const;
    bool __fastcall GetPrimaryDiagnostic(TCompilerDiagnostic& AOutDiag) const;
    bool __fastcall FindDiagnosticNearCursor(const System::UnicodeString& AFilePath,
                                             int ACursorLine,
                                             TCompilerDiagnostic& AOutDiag) const;
    System::UnicodeString __fastcall FormatDiagnosticsSummary(int AMaxItems = 20) const;

    static bool __fastcall IsHeaderFilePath(const System::UnicodeString& AFilePath);
    static bool __fastcall RequiresAutonomousAgent(const TCompilerDiagnostic& APrimary,
                                                   const std::vector<TCompilerDiagnostic>& AAll);
    static System::UnicodeString __fastcall SeverityToString(TDiagnosticSeverity ASeverity);
    static System::UnicodeString __fastcall FormatDiagnosticLine(const TCompilerDiagnostic& ADiag);
    static System::UnicodeString __fastcall BuildSingleFileFixPrompt(
        const TCompilerDiagnostic& ADiag,
        const System::UnicodeString& AFilePath,
        int AFocusLine,
        int AStartLine,
        int AEndLine,
        const System::UnicodeString& ANumberedWindow);
    static bool __fastcall TryExtractCodeFixFromReply(const System::UnicodeString& AReply,
                                                      System::UnicodeString& AOutCode);

    static std::vector<TCompilerDiagnostic> __fastcall CollectModuleErrors();
    static std::vector<TCompilerDiagnostic> __fastcall ParseDiagnosticsFromText(
        const System::UnicodeString& AText,
        const System::UnicodeString& AProjectDir);
    static std::vector<TCompilerDiagnostic> __fastcall MergeDiagnostics(
        const std::vector<TCompilerDiagnostic>& APrimary,
        const std::vector<TCompilerDiagnostic>& ASecondary);
    static System::UnicodeString __fastcall RunMsBuildDiagnosticCapture(
        const System::UnicodeString& AProjectPath,
        const System::UnicodeString& AConfigName,
        const System::UnicodeString& APlatformName,
        const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
        bool& AOutRanSuccessfully,
        int& AOutExitCode);
};

//---------------------------------------------------------------------------
#endif
