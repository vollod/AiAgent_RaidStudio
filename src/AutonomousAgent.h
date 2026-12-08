//---------------------------------------------------------------------------
#ifndef AutonomousAgentH
#define AutonomousAgentH
//---------------------------------------------------------------------------
#include <System.Classes.hpp>
#include <Vcl.Graphics.hpp>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#include <ToolsAPI.hpp>
#pragma clang diagnostic pop
#include <atomic>
#include <functional>
#include <memory>
#include <vector>
#include "AgentSettings.h"
#include "AgentLLMClient.h"
#include "CompilerErrorFixer.h"
//---------------------------------------------------------------------------

struct TPendingFileEdit
{
    System::UnicodeString ToolCallId;
    System::UnicodeString FilePath;
    System::UnicodeString NewContent;
    System::UnicodeString DiffPreview;
    int StartLine;
    int EndLine;
    int OldLineCount;
    int NewLineCount;

    TPendingFileEdit();
};

struct TAgentCallbacks
{
    std::function<void(int Step, int MaxSteps)> OnStepStarted;
    std::function<void(const System::UnicodeString& PhaseText, bool Active)> OnActivityChanged;
    std::function<void(const System::UnicodeString& DeltaText)> OnTextDelta;
    std::function<void(const System::UnicodeString& DeltaReasoning)> OnReasoningDelta;
    std::function<void(int EstimatedTokens, int LimitTokens)> OnContextTokensChanged;
    std::function<void(const System::UnicodeString& Text)> OnLog;
    std::function<void(const System::UnicodeString& Title,
                       const System::UnicodeString& Body,
                       System::Uitypes::TColor HeaderColor)> OnMessage;
    std::function<void(const System::UnicodeString& Title,
                       const System::UnicodeString& DiffText)> OnDiff;
    std::function<void(const TPendingFileEdit& PendingEdit)> OnEditConfirmationRequired;
    std::function<void(bool Success, bool Cancelled, const System::UnicodeString& Summary)> OnFinished;
};

class TProjectToolExecutor
{
public:
    static Toolsapi::_di_IOTAProject __fastcall GetActiveProject();
    static std::vector<System::UnicodeString> __fastcall GetProjectFilesList(
        const Toolsapi::_di_IOTAProject& AProject,
        bool AIncludeFullPaths = true);
    static System::UnicodeString __fastcall ResolveProjectFilePath(
        const Toolsapi::_di_IOTAProject& AProject,
        const System::UnicodeString& ARequestedPath);

    static System::UnicodeString __fastcall ExecuteGetProjectFiles();
    static System::UnicodeString __fastcall ExecuteSearchInFiles(const System::UnicodeString& AArgumentsJson);
    static System::UnicodeString __fastcall ExecuteReadFile(const System::UnicodeString& AArgumentsJson);
    static bool __fastcall PreparePatchFile(const System::UnicodeString& AArgumentsJson,
                                            bool AReadOnlyMode,
                                            TPendingFileEdit& AOutPending,
                                            System::UnicodeString& AOutErrorJson);
    static bool __fastcall PrepareEditFile(const System::UnicodeString& AArgumentsJson,
                                           bool AReadOnlyMode,
                                           TPendingFileEdit& AOutPending,
                                           System::UnicodeString& AOutErrorJson);
    static System::UnicodeString __fastcall ApplyPreparedEdit(const TPendingFileEdit& APending);
    static void __fastcall ExecuteCompileProjectAsync(
        const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
        const std::shared_ptr<std::atomic<bool>>& AAliveFlag,
        const std::shared_ptr<TCompilerErrorFixer>& AErrorFixer,
        std::function<void(const System::UnicodeString& ResultJson)> AOnDone);
};

class TAutonomousAgent
{
public:
    static constexpr int kDefaultMaxSteps = 10;

private:
    std::unique_ptr<TAgentLLMClient> FLLMClient;
    std::shared_ptr<TCompilerErrorFixer> FErrorFixer;
    std::shared_ptr<std::atomic<bool>> FAliveFlag;
    TLLMCancelToken FCancelToken;

    TAgentSettings FSettings;
    TAgentCallbacks FCallbacks;
    std::vector<TLLMMessage> FHistory;
    System::UnicodeString FFinalAssistantReply;

    std::vector<TLLMToolCall> FPendingToolCalls;
    size_t FPendingToolIndex;

    TPendingFileEdit FPendingEdit;
    bool FHasPendingEdit;
    bool FIsRunning;
    int FCurrentStep;
    int FMaxSteps;
    int FCurrentReasoningChars;
    unsigned __int64 FLastReasoningUiTick;

    void __fastcall MaybeCompactHistory();
    void __fastcall RunNextStep();
    void __fastcall ProcessNextToolCall();
    void __fastcall AppendToolResultAndContinue(const TLLMToolCall& ACall,
                                                const System::UnicodeString& AResultJson);
    void __fastcall FinishAgent(bool ASuccess, bool ACancelled, const System::UnicodeString& ASummary);

public:
    TAutonomousAgent();
    ~TAutonomousAgent();

    void __fastcall SetErrorFixer(const std::shared_ptr<TCompilerErrorFixer>& AErrorFixer);
    void __fastcall StartTask(const TAgentSettings& ASettings,
                              const std::vector<TLLMMessage>& AContextMessages,
                              const System::UnicodeString& AUserPrompt,
                              const TAgentCallbacks& ACallbacks,
                              int AMaxSteps = kDefaultMaxSteps);
    void __fastcall ConfirmPendingEdit(bool AApproved);
    void __fastcall Cancel();

    bool __fastcall IsRunning() const;
    bool __fastcall HasPendingEdit() const;
    int __fastcall GetCurrentStep() const;
    int __fastcall GetMaxSteps() const;
    const System::UnicodeString& __fastcall GetFinalAssistantReply() const;
};

//---------------------------------------------------------------------------
#endif
