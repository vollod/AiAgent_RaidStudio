//---------------------------------------------------------------------------
#ifndef AgentChatPanelH
#define AgentChatPanelH
//---------------------------------------------------------------------------
#include <System.Classes.hpp>
#include <Vcl.Controls.hpp>
#include <Vcl.ExtCtrls.hpp>
#include <Vcl.StdCtrls.hpp>
#include <Vcl.ComCtrls.hpp>
#include <Vcl.Graphics.hpp>
#include <DesignIntf.hpp>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>
#include "AgentSettings.h"
#include "AgentLLMClient.h"
#include "AutonomousAgent.h"
#include "CompilerErrorFixer.h"
//---------------------------------------------------------------------------

enum class TTranscriptEntryKind : unsigned char
{
    Message = 0,
    Reasoning = 1,
    Diff = 2,
    Log = 3
};

struct TTranscriptEntry
{
    TTranscriptEntryKind Kind;
    System::UnicodeString Title;
    System::UnicodeString Body;
    System::Uitypes::TColor HeaderColor;
    bool BoldHeader;

    TTranscriptEntry();
};

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winconsistent-missing-override"
class TAgentChatPanel : public Vcl::Extctrls::TPanel
{
private:
    Vcl::Extctrls::TPanel* FTopToolbar;
    Vcl::Stdctrls::TComboBox* FModeCombo;
    Vcl::Stdctrls::TComboBox* FProfileCombo;
    Vcl::Stdctrls::TButton* FClearButton;
    Vcl::Stdctrls::TButton* FSettingsButton;
    Vcl::Stdctrls::TButton* FHelpButton;

    Vcl::Extctrls::TPanel* FActivityPanel;
    Vcl::Stdctrls::TLabel* FActivityLabel;
    Vcl::Comctrls::TProgressBar* FActivityProgress;
    Vcl::Extctrls::TTimer* FActivityTimer;

    Vcl::Extctrls::TPanel* FOptionsBar;
    Vcl::Stdctrls::TCheckBox* FShowThinkingCheck;
    Vcl::Stdctrls::TCheckBox* FReadOnlyCheck;
    Vcl::Stdctrls::TCheckBox* FAutoApproveCheck;
    Vcl::Stdctrls::TButton* FCompactButton;

    Vcl::Comctrls::TRichEdit* FChatHistory;
    Vcl::Extctrls::TPanel* FConfirmPanel;
    Vcl::Stdctrls::TLabel* FConfirmLabel;
    Vcl::Stdctrls::TButton* FApproveEditButton;
    Vcl::Stdctrls::TButton* FRejectEditButton;
    Vcl::Extctrls::TSplitter* FInputSplitter;

    Vcl::Extctrls::TPanel* FBottomPanel;
    Vcl::Extctrls::TPanel* FActionBar;
    Vcl::Stdctrls::TButton* FFixErrorsButton;
    Vcl::Stdctrls::TLabel* FStatusLabel;
    Vcl::Stdctrls::TButton* FSendButton;
    Vcl::Stdctrls::TButton* FStopButton;
    Vcl::Stdctrls::TMemo* FPromptMemo;

    TAgentSettings FSettings;
    bool FIsGenerating;
    bool FUiBuilt;
    bool FControlsInitialized;
    bool FUpdatingOptionControls;
    bool FAssistantHeaderPrinted;
    bool FReasoningHeaderPrinted;
    bool FInsideThinkTag;
    System::UnicodeString FStreamTagCarry;
    System::UnicodeString FActiveAssistantBuffer;
    System::UnicodeString FActiveReasoningBuffer;
    int FCurrentChatReasoningChars;
    unsigned __int64 FLastChatReasoningTick;
    int FLastKnownAgentTokens;

    int FActivitySpinnerIndex;
    int FActivityProgressPos;
    unsigned __int64 FActivityStartTick;
    bool FActivityActive;
    System::UnicodeString FActivityPhaseText;
    std::function<void()> FOnDestroyedCallback;

    std::unique_ptr<TAgentLLMClient> FLLMClient;
    std::unique_ptr<TAutonomousAgent> FAgent;
    std::shared_ptr<TCompilerErrorFixer> FErrorFixer;
    std::shared_ptr<std::atomic<bool>> FAliveFlag;
    TLLMCancelToken FActiveCancelToken;
    std::vector<TLLMMessage> FConversationHistory;
    std::vector<TTranscriptEntry> FTranscriptEntries;
    System::UnicodeString FCurrentAssistantReply;

    bool FHasPendingCodeFix;
    TPendingCodeFix FPendingCodeFix;

    void __fastcall BuildUI();
    void __fastcall SyncOptionControlsFromSettings();
    void __fastcall UpdateStatusBar();
    void __fastcall UpdateControlStates();
    void __fastcall UpdateContextMeter();
    void __fastcall SetActivityIndicator(const System::UnicodeString& APhaseText, bool AActive);
    void __fastcall RefreshActivityDisplay();

    void __fastcall EnsureAssistantHeader();
    void __fastcall EnsureReasoningHeader();
    void __fastcall AppendVisibleStreamChunk(const System::UnicodeString& AChunk);
    void __fastcall AppendReasoningDelta(const System::UnicodeString& ADelta,
                                           const System::UnicodeString& APhasePrefix);
    void __fastcall AppendStreamDelta(const System::UnicodeString& ADelta,
                                        const System::UnicodeString& APhasePrefix = L"Chat");
    void __fastcall FinishStreamBlock();

    void __fastcall RenderMessageToRichEdit(const System::UnicodeString& ASender,
                                            const System::UnicodeString& AText,
                                            System::Uitypes::TColor AHeaderColor,
                                            bool ABoldHeader);
    void __fastcall RenderReasoningToRichEdit(const System::UnicodeString& ATitle,
                                              const System::UnicodeString& AText);
    void __fastcall RenderDiffToRichEdit(const System::UnicodeString& ATitle,
                                         const System::UnicodeString& ADiffText);
    void __fastcall RenderLogToRichEdit(const System::UnicodeString& AText);
    void __fastcall RebuildChatTranscript();
    void __fastcall AppendDiffMessage(const System::UnicodeString& ATitle,
                                      const System::UnicodeString& ADiffText);

    int __fastcall EstimateChatPromptTokens(const std::vector<TLLMMessage>& AHistory) const;
    void __fastcall CompactConversationHistory(bool AAutomatic);
    System::UnicodeString __fastcall ExpandPromptShortcuts(const System::UnicodeString& ARawPrompt);

    void __fastcall ShowPendingEditConfirmation(const TPendingFileEdit& APendingEdit);
    void __fastcall ShowPendingCodeFixConfirmation(const TPendingCodeFix& APendingFix);
    void __fastcall HidePendingEditConfirmation();
    void __fastcall StartAutonomousPrompt(const System::UnicodeString& ADisplaySender,
                                            const System::UnicodeString& ADisplayText,
                                            const System::UnicodeString& AAgentPrompt,
                                            bool ASwitchComboToAgent);
    void __fastcall StartSingleFileFix(const TCompilerDiagnostic& ADiag,
                                         const System::UnicodeString& AFilePath,
                                         int AFocusLine,
                                         const System::UnicodeString& AUserTitle);

    void __fastcall OnActivityTimer(System::TObject* Sender);
    void __fastcall OnModeChange(System::TObject* Sender);
    void __fastcall OnProfileChange(System::TObject* Sender);
    void __fastcall OnShowThinkingClick(System::TObject* Sender);
    void __fastcall OnReadOnlyClick(System::TObject* Sender);
    void __fastcall OnAutoApproveClick(System::TObject* Sender);
    void __fastcall OnCompactClick(System::TObject* Sender);
    void __fastcall OnSendClick(System::TObject* Sender);
    void __fastcall OnStopClick(System::TObject* Sender);
    void __fastcall OnFixErrorsClick(System::TObject* Sender);
    void __fastcall OnClearClick(System::TObject* Sender);
    void __fastcall OnSettingsClick(System::TObject* Sender);
    void __fastcall OnHelpClick(System::TObject* Sender);
    void __fastcall OnApproveEditClick(System::TObject* Sender);
    void __fastcall OnRejectEditClick(System::TObject* Sender);
    void __fastcall OnPromptKeyDown(System::TObject* Sender, System::Word& Key,
                                    System::Classes::TShiftState Shift);
    void __fastcall OnPromptKeyPress(System::TObject* Sender, System::WideChar& Key);

protected:
    virtual void __fastcall SetParent(Vcl::Controls::TWinControl* AParent) override;
    virtual void __fastcall CreateWnd() override;

public:
    __fastcall TAgentChatPanel(System::Classes::TComponent* AOwner);
    __fastcall virtual ~TAgentChatPanel() override;

    void __fastcall EnsureUIBuilt();
    void __fastcall SetOnDestroyedCallback(std::function<void()> ACallback);
    void __fastcall SetErrorFixer(const std::shared_ptr<TCompilerErrorFixer>& AErrorFixer);
    void __fastcall InitializeWelcomeMessages();
    void __fastcall AppendMessage(const System::UnicodeString& ASender,
                                const System::UnicodeString& AText,
                                System::Uitypes::TColor AHeaderColor,
                                bool ABoldHeader = true);
    void __fastcall AppendLog(const System::UnicodeString& AText);
    void __fastcall InjectEditorContext(const System::UnicodeString& AHeader,
                                      const System::UnicodeString& ABody);
    void __fastcall SendPrompt();
    void __fastcall CancelGeneration();
    void __fastcall FixBuildErrors();
    void __fastcall FixErrorAtCursor();
    void __fastcall FocusPromptInput();
    void __fastcall RefreshThemeColors();

    TAgentMode __fastcall GetCurrentMode() const;
    const TAgentSettings& __fastcall GetSettings() const;

    Designintf::TEditState __fastcall GetHostEditState() const;
    bool __fastcall ExecuteHostEditAction(Designintf::TEditAction Action);
};
#pragma clang diagnostic pop

//---------------------------------------------------------------------------
#endif
