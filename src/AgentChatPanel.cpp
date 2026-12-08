//---------------------------------------------------------------------------
#pragma hdrstop

#include "AgentChatPanel.h"
#include "EditorHelper.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#include <ToolsAPI.hpp>
#pragma clang diagnostic pop
#include <Vcl.Themes.hpp>
#include <Winapi.Windows.hpp>
#include <Winapi.Messages.hpp>
#include <System.SysUtils.hpp>
#include <algorithm>
#include <cwctype>
#include <memory>
#include <string>
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

namespace
{
    System::UnicodeString __fastcall NormalizeLineBreaksForRichEdit(const System::UnicodeString& AText)
    {
        System::UnicodeString normalized = System::Sysutils::StringReplace(
            AText, L"\r\n", L"\n",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
        return System::Sysutils::StringReplace(
            normalized, L"\n", L"\r\n",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
    }

    System::UnicodeString __fastcall FormatTokenCountK(int ATokens)
    {
        if (ATokens <= 0)
        {
            return L"0k";
        }
        if (ATokens < 10000)
        {
            return System::Sysutils::FormatFloat(L"0.0", static_cast<double>(ATokens) / 1000.0) + L"k";
        }
        return System::Sysutils::IntToStr((ATokens + 500) / 1000) + L"k";
    }

    bool __fastcall IsShortcutBoundaryChar(wchar_t ACh)
    {
        return std::iswalnum(static_cast<wint_t>(ACh)) == 0 && ACh != L'_';
    }

    bool __fastcall ContainsPromptShortcut(const System::UnicodeString& AText,
                                           const wchar_t* AToken)
    {
        const std::wstring hay = System::Sysutils::LowerCase(AText).c_str();
        const std::wstring needle = System::Sysutils::LowerCase(System::UnicodeString(AToken)).c_str();
        if (needle.empty())
        {
            return false;
        }

        size_t pos = 0;
        while ((pos = hay.find(needle, pos)) != std::wstring::npos)
        {
            const bool leftOk = (pos == 0) || IsShortcutBoundaryChar(hay[pos - 1]);
            const size_t after = pos + needle.size();
            const bool rightOk = (after >= hay.size()) || IsShortcutBoundaryChar(hay[after]);
            if (leftOk && rightOk)
            {
                return true;
            }
            pos = after;
        }
        return false;
    }

    size_t __fastcall FindCaseInsensitive(const std::wstring& AHaystack,
                                          const std::wstring& ANeedleLower,
                                          size_t AFromPos)
    {
        if (ANeedleLower.empty() || AFromPos >= AHaystack.size())
        {
            return std::wstring::npos;
        }
        const size_t nLen = ANeedleLower.size();
        if (AHaystack.size() < nLen)
        {
            return std::wstring::npos;
        }
        for (size_t i = AFromPos; i + nLen <= AHaystack.size(); ++i)
        {
            bool match = true;
            for (size_t j = 0; j < nLen; ++j)
            {
                if (static_cast<wchar_t>(std::towlower(AHaystack[i + j])) != ANeedleLower[j])
                {
                    match = false;
                    break;
                }
            }
            if (match)
            {
                return i;
            }
        }
        return std::wstring::npos;
    }

    size_t __fastcall ComputeTagCarryOverlap(const std::wstring& AText,
                                             const std::wstring& ATagLower)
    {
        const size_t maxCheck = std::min(AText.size(), ATagLower.size() - 1);
        for (size_t k = maxCheck; k >= 1; --k)
        {
            bool match = true;
            const size_t start = AText.size() - k;
            for (size_t j = 0; j < k; ++j)
            {
                if (static_cast<wchar_t>(std::towlower(AText[start + j])) != ATagLower[j])
                {
                    match = false;
                    break;
                }
            }
            if (match)
            {
                return k;
            }
        }
        return 0;
    }
}
//---------------------------------------------------------------------------

TTranscriptEntry::TTranscriptEntry()
    : Kind(TTranscriptEntryKind::Message)
    , HeaderColor(Vcl::Graphics::clWindowText)
    , BoldHeader(true)
{
}
//---------------------------------------------------------------------------

__fastcall TAgentChatPanel::TAgentChatPanel(System::Classes::TComponent* AOwner)
    : Vcl::Extctrls::TPanel(AOwner)
    , FTopToolbar(nullptr)
    , FModeCombo(nullptr)
    , FProfileCombo(nullptr)
    , FClearButton(nullptr)
    , FSettingsButton(nullptr)
    , FHelpButton(nullptr)
    , FActivityPanel(nullptr)
    , FActivityLabel(nullptr)
    , FActivityProgress(nullptr)
    , FActivityTimer(nullptr)
    , FOptionsBar(nullptr)
    , FShowThinkingCheck(nullptr)
    , FReadOnlyCheck(nullptr)
    , FAutoApproveCheck(nullptr)
    , FCompactButton(nullptr)
    , FChatHistory(nullptr)
    , FConfirmPanel(nullptr)
    , FConfirmLabel(nullptr)
    , FApproveEditButton(nullptr)
    , FRejectEditButton(nullptr)
    , FInputSplitter(nullptr)
    , FBottomPanel(nullptr)
    , FActionBar(nullptr)
    , FFixErrorsButton(nullptr)
    , FStatusLabel(nullptr)
    , FSendButton(nullptr)
    , FStopButton(nullptr)
    , FPromptMemo(nullptr)
    , FIsGenerating(false)
    , FUiBuilt(false)
    , FControlsInitialized(false)
    , FUpdatingOptionControls(false)
    , FAssistantHeaderPrinted(false)
    , FReasoningHeaderPrinted(false)
    , FInsideThinkTag(false)
    , FCurrentChatReasoningChars(0)
    , FLastChatReasoningTick(0)
    , FLastKnownAgentTokens(-1)
    , FActivitySpinnerIndex(0)
    , FActivityProgressPos(0)
    , FActivityStartTick(0)
    , FActivityActive(false)
    , FActivityPhaseText(L"Ready")
    , FLLMClient(new TAgentLLMClient())
    , FAgent(new TAutonomousAgent())
    , FAliveFlag(std::make_shared<std::atomic<bool>>(true))
    , FHasPendingCodeFix(false)
{
    FSettings = TAgentSettingsStore::Load();
    Align = Vcl::Controls::TAlign::alClient;
    BevelOuter = Vcl::Controls::bvNone;
    Caption = L"";
    Visible = true;
}
//---------------------------------------------------------------------------

__fastcall TAgentChatPanel::~TAgentChatPanel()
{
    if (FActivityTimer != nullptr)
    {
        FActivityTimer->Enabled = false;
    }
    if (FAliveFlag)
    {
        FAliveFlag->store(false);
    }
    FActiveCancelToken.Cancel();
    if (FErrorFixer)
    {
        FErrorFixer->SetOnDiagnosticsChanged(nullptr);
    }
    if (FAgent)
    {
        FAgent->Cancel();
    }
    if (FLLMClient)
    {
        FLLMClient->CancelActive();
    }

    if (FOnDestroyedCallback)
    {
        FOnDestroyedCallback();
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::SetOnDestroyedCallback(std::function<void()> ACallback)
{
    FOnDestroyedCallback = ACallback;
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::SetErrorFixer(const std::shared_ptr<TCompilerErrorFixer>& AErrorFixer)
{
    if (FErrorFixer)
    {
        FErrorFixer->SetOnDiagnosticsChanged(nullptr);
    }

    FErrorFixer = AErrorFixer;
    if (FAgent)
    {
        FAgent->SetErrorFixer(FErrorFixer);
    }

    if (FErrorFixer)
    {
        std::shared_ptr<std::atomic<bool>> aliveFlag = FAliveFlag;
        FErrorFixer->SetOnDiagnosticsChanged([this, aliveFlag]() {
            if (aliveFlag && !aliveFlag->load())
            {
                return;
            }
            UpdateControlStates();
            if (!FActivityActive && FErrorFixer)
            {
                if (FErrorFixer->HasDiagnostics())
                {
                    SetActivityIndicator(FErrorFixer->GetSummaryBadgeText(), false);
                }
                else if (FActivityPhaseText.Pos(L"Build:") == 1 ||
                         FActivityPhaseText.Pos(L"No build") == 1)
                {
                    SetActivityIndicator(L"Ready", false);
                }
            }
            UpdateStatusBar();
        });
    }

    UpdateControlStates();
    UpdateStatusBar();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::SetParent(Vcl::Controls::TWinControl* AParent)
{
    Vcl::Extctrls::TPanel::SetParent(AParent);
    if (AParent != nullptr)
    {
        EnsureUIBuilt();
        Align = Vcl::Controls::TAlign::alClient;
        Visible = true;
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::EnsureUIBuilt()
{
    if (FUiBuilt)
    {
        return;
    }

    FUiBuilt = true;
    BuildUI();
    SyncOptionControlsFromSettings();
    UpdateStatusBar();
    UpdateContextMeter();
    UpdateControlStates();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::CreateWnd()
{
    EnsureUIBuilt();
    Vcl::Extctrls::TPanel::CreateWnd();

    FUpdatingOptionControls = true;
    if (FModeCombo != nullptr && FModeCombo->Items->Count == 0)
    {
        FModeCombo->Items->Add(L"Chat");
        FModeCombo->Items->Add(L"Agent");
        FModeCombo->ItemIndex = (FSettings.DefaultMode == TAgentMode::Agent) ? 1 : 0;
    }
    if (FProfileCombo != nullptr && FProfileCombo->Items->Count == 0)
    {
        FProfileCombo->Items->Add(L"Fast");
        FProfileCombo->Items->Add(L"Deep");
        FProfileCombo->ItemIndex = (FSettings.ActiveProfileIndex == 1) ? 1 : 0;
    }
    FUpdatingOptionControls = false;

    SyncOptionControlsFromSettings();
    UpdateStatusBar();
    UpdateContextMeter();
    UpdateControlStates();

    if (!FControlsInitialized)
    {
        FControlsInitialized = true;
        std::shared_ptr<std::atomic<bool>> aliveFlag = FAliveFlag;
        System::Classes::TThread::ForceQueue(
            nullptr,
            [this, aliveFlag]() {
                if (aliveFlag && !aliveFlag->load())
                {
                    return;
                }
                if (!HandleAllocated() || Vcl::Forms::GetParentForm(this) == nullptr)
                {
                    return;
                }
                RefreshThemeColors();
                InitializeWelcomeMessages();
                Realign();
            });
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::BuildUI()
{
    Align = Vcl::Controls::TAlign::alClient;
    BevelOuter = Vcl::Controls::bvNone;
    Caption = L"";
    Visible = true;

    // Верхняя панель: режим (Chat/Agent), профиль (Fast/Deep), Clear, Settings и '?'
    FTopToolbar = new Vcl::Extctrls::TPanel(this);
    FTopToolbar->Parent = this;
    FTopToolbar->Align = Vcl::Controls::TAlign::alTop;
    FTopToolbar->Top = 0;
    FTopToolbar->Height = 36;
    FTopToolbar->BevelOuter = Vcl::Controls::bvNone;
    FTopToolbar->Padding->SetBounds(8, 5, 8, 5);
    FTopToolbar->Visible = true;

    FHelpButton = new Vcl::Stdctrls::TButton(FTopToolbar);
    FHelpButton->Parent = FTopToolbar;
    FHelpButton->Align = Vcl::Controls::TAlign::alRight;
    FHelpButton->Left = 400;
    FHelpButton->Width = 28;
    FHelpButton->Caption = L"?";
    FHelpButton->Hint = L"Quick Guide: controls, shortcuts, tools & module architecture";
    FHelpButton->ShowHint = true;
    FHelpButton->Visible = true;
    FHelpButton->OnClick = OnHelpClick;

    FSettingsButton = new Vcl::Stdctrls::TButton(FTopToolbar);
    FSettingsButton->Parent = FTopToolbar;
    FSettingsButton->Align = Vcl::Controls::TAlign::alRight;
    FSettingsButton->AlignWithMargins = true;
    FSettingsButton->Margins->SetBounds(0, 0, 4, 0);
    FSettingsButton->Left = 300;
    FSettingsButton->Width = 58;
    FSettingsButton->Caption = L"Settings";
    FSettingsButton->Visible = true;
    FSettingsButton->OnClick = OnSettingsClick;

    FClearButton = new Vcl::Stdctrls::TButton(FTopToolbar);
    FClearButton->Parent = FTopToolbar;
    FClearButton->Align = Vcl::Controls::TAlign::alRight;
    FClearButton->AlignWithMargins = true;
    FClearButton->Margins->SetBounds(0, 0, 4, 0);
    FClearButton->Left = 200;
    FClearButton->Width = 46;
    FClearButton->Caption = L"Clear";
    FClearButton->Visible = true;
    FClearButton->OnClick = OnClearClick;

    FProfileCombo = new Vcl::Stdctrls::TComboBox(FTopToolbar);
    FProfileCombo->Parent = FTopToolbar;
    FProfileCombo->Align = Vcl::Controls::TAlign::alRight;
    FProfileCombo->AlignWithMargins = true;
    FProfileCombo->Margins->SetBounds(0, 1, 4, 0);
    FProfileCombo->Left = 100;
    FProfileCombo->Width = 60;
    FProfileCombo->Style = Vcl::Stdctrls::TComboBoxStyle::csDropDownList;
    FProfileCombo->Hint = L"Active LLM profile: Fast (4B/9B) or Deep (Strata 35B)";
    FProfileCombo->ShowHint = true;
    FProfileCombo->Visible = true;
    FProfileCombo->OnChange = OnProfileChange;

    FModeCombo = new Vcl::Stdctrls::TComboBox(FTopToolbar);
    FModeCombo->Parent = FTopToolbar;
    FModeCombo->Align = Vcl::Controls::TAlign::alClient;
    FModeCombo->AlignWithMargins = true;
    FModeCombo->Margins->SetBounds(0, 1, 4, 0);
    FModeCombo->Style = Vcl::Stdctrls::TComboBoxStyle::csDropDownList;
    FModeCombo->Visible = true;
    FModeCombo->OnChange = OnModeChange;

    // Индикатор активности агента и прогресс-бар
    FActivityPanel = new Vcl::Extctrls::TPanel(this);
    FActivityPanel->Parent = this;
    FActivityPanel->Align = Vcl::Controls::TAlign::alTop;
    FActivityPanel->Top = 40;
    FActivityPanel->Height = 26;
    FActivityPanel->BevelOuter = Vcl::Controls::bvLowered;
    FActivityPanel->Padding->SetBounds(8, 3, 8, 3);
    FActivityPanel->Visible = true;

    FActivityProgress = new Vcl::Comctrls::TProgressBar(FActivityPanel);
    FActivityProgress->Parent = FActivityPanel;
    FActivityProgress->Align = Vcl::Controls::TAlign::alRight;
    FActivityProgress->Width = 56;
    FActivityProgress->Min = 0;
    FActivityProgress->Max = 100;
    FActivityProgress->Position = 0;
    FActivityProgress->Visible = false;

    FActivityLabel = new Vcl::Stdctrls::TLabel(FActivityPanel);
    FActivityLabel->Parent = FActivityPanel;
    FActivityLabel->Align = Vcl::Controls::TAlign::alClient;
    FActivityLabel->Layout = Vcl::Stdctrls::TTextLayout::tlCenter;
    FActivityLabel->Caption = L"Ready";
    FActivityLabel->ShowHint = true;
    FActivityLabel->Visible = true;

    FActivityTimer = new Vcl::Extctrls::TTimer(this);
    FActivityTimer->Enabled = false;
    FActivityTimer->Interval = 200;
    FActivityTimer->OnTimer = OnActivityTimer;

    // Панель опций Этапа 7: Show thinking | Read-Only | Auto-Approve | Счётчик и сжатие контекста
    FOptionsBar = new Vcl::Extctrls::TPanel(this);
    FOptionsBar->Parent = this;
    FOptionsBar->Align = Vcl::Controls::TAlign::alTop;
    FOptionsBar->Top = 80;
    FOptionsBar->Height = 26;
    FOptionsBar->BevelOuter = Vcl::Controls::bvNone;
    FOptionsBar->Padding->SetBounds(8, 2, 8, 2);
    FOptionsBar->Visible = true;

    FCompactButton = new Vcl::Stdctrls::TButton(FOptionsBar);
    FCompactButton->Parent = FOptionsBar;
    FCompactButton->Align = Vcl::Controls::TAlign::alRight;
    FCompactButton->Left = 400;
    FCompactButton->Width = 86;
    FCompactButton->Caption = L"Ctx: 0k/32k";
    FCompactButton->Hint = L"Estimated context usage. Click to compact conversation history.";
    FCompactButton->ShowHint = true;
    FCompactButton->Visible = true;
    FCompactButton->OnClick = OnCompactClick;

    FAutoApproveCheck = new Vcl::Stdctrls::TCheckBox(FOptionsBar);
    FAutoApproveCheck->Parent = FOptionsBar;
    FAutoApproveCheck->Align = Vcl::Controls::TAlign::alRight;
    FAutoApproveCheck->AlignWithMargins = true;
    FAutoApproveCheck->Margins->SetBounds(0, 0, 4, 0);
    FAutoApproveCheck->Left = 300;
    FAutoApproveCheck->Width = 114;
    FAutoApproveCheck->Caption = L"Auto-Approve";
    FAutoApproveCheck->Hint = L"Auto-apply non-.dfm/.fmx edits without confirmation (Read-Only still blocks writes)";
    FAutoApproveCheck->ShowHint = true;
    FAutoApproveCheck->Visible = true;
    FAutoApproveCheck->OnClick = OnAutoApproveClick;

    FReadOnlyCheck = new Vcl::Stdctrls::TCheckBox(FOptionsBar);
    FReadOnlyCheck->Parent = FOptionsBar;
    FReadOnlyCheck->Align = Vcl::Controls::TAlign::alRight;
    FReadOnlyCheck->AlignWithMargins = true;
    FReadOnlyCheck->Margins->SetBounds(0, 0, 4, 0);
    FReadOnlyCheck->Left = 200;
    FReadOnlyCheck->Width = 82;
    FReadOnlyCheck->Caption = L"Read-Only";
    FReadOnlyCheck->Hint = L"Inspection mode: blocks edit_file, patch_file and Apply Edit";
    FReadOnlyCheck->ShowHint = true;
    FReadOnlyCheck->Visible = true;
    FReadOnlyCheck->OnClick = OnReadOnlyClick;

    FShowThinkingCheck = new Vcl::Stdctrls::TCheckBox(FOptionsBar);
    FShowThinkingCheck->Parent = FOptionsBar;
    FShowThinkingCheck->Align = Vcl::Controls::TAlign::alClient;
    FShowThinkingCheck->Caption = L"Show thinking";
    FShowThinkingCheck->Hint = L"Expand or collapse <think> and reasoning_content blocks";
    FShowThinkingCheck->ShowHint = true;
    FShowThinkingCheck->Visible = true;
    FShowThinkingCheck->OnClick = OnShowThinkingClick;

    // Нижняя панель ввода запроса (TMemo + Fix Build + Send / Stop)
    FBottomPanel = new Vcl::Extctrls::TPanel(this);
    FBottomPanel->Parent = this;
    FBottomPanel->Align = Vcl::Controls::TAlign::alBottom;
    FBottomPanel->Height = 152;
    FBottomPanel->Constraints->MinHeight = 100;
    FBottomPanel->BevelOuter = Vcl::Controls::bvNone;
    FBottomPanel->Padding->SetBounds(8, 6, 8, 8);
    FBottomPanel->Visible = true;

    FActionBar = new Vcl::Extctrls::TPanel(FBottomPanel);
    FActionBar->Parent = FBottomPanel;
    FActionBar->Align = Vcl::Controls::TAlign::alBottom;
    FActionBar->Height = 32;
    FActionBar->BevelOuter = Vcl::Controls::bvNone;
    FActionBar->Padding->SetBounds(0, 4, 0, 0);
    FActionBar->Visible = true;

    FFixErrorsButton = new Vcl::Stdctrls::TButton(FActionBar);
    FFixErrorsButton->Parent = FActionBar;
    FFixErrorsButton->Align = Vcl::Controls::TAlign::alLeft;
    FFixErrorsButton->AlignWithMargins = true;
    FFixErrorsButton->Margins->SetBounds(0, 0, 6, 0);
    FFixErrorsButton->Width = 86;
    FFixErrorsButton->Caption = L"Fix Build";
    FFixErrorsButton->Hint = L"Analyze and fix compiler errors/warnings from the last build";
    FFixErrorsButton->ShowHint = true;
    FFixErrorsButton->Enabled = false;
    FFixErrorsButton->Visible = true;
    FFixErrorsButton->OnClick = OnFixErrorsClick;

    FStopButton = new Vcl::Stdctrls::TButton(FActionBar);
    FStopButton->Parent = FActionBar;
    FStopButton->Align = Vcl::Controls::TAlign::alRight;
    FStopButton->AlignWithMargins = true;
    FStopButton->Margins->SetBounds(4, 0, 0, 0);
    FStopButton->Width = 52;
    FStopButton->Caption = L"Stop";
    FStopButton->Visible = true;
    FStopButton->OnClick = OnStopClick;

    FSendButton = new Vcl::Stdctrls::TButton(FActionBar);
    FSendButton->Parent = FActionBar;
    FSendButton->Align = Vcl::Controls::TAlign::alRight;
    FSendButton->AlignWithMargins = true;
    FSendButton->Margins->SetBounds(4, 0, 0, 0);
    FSendButton->Width = 58;
    FSendButton->Caption = L"Send";
    FSendButton->Visible = true;
    FSendButton->OnClick = OnSendClick;

    FStatusLabel = new Vcl::Stdctrls::TLabel(FActionBar);
    FStatusLabel->Parent = FActionBar;
    FStatusLabel->Align = Vcl::Controls::TAlign::alClient;
    FStatusLabel->Layout = Vcl::Stdctrls::TTextLayout::tlCenter;
    FStatusLabel->ShowHint = true;
    FStatusLabel->Visible = true;

    FPromptMemo = new Vcl::Stdctrls::TMemo(FBottomPanel);
    FPromptMemo->Parent = FBottomPanel;
    FPromptMemo->Align = Vcl::Controls::TAlign::alClient;
    FPromptMemo->ScrollBars = System::Uitypes::TScrollStyle::ssVertical;
    FPromptMemo->WordWrap = true;
    FPromptMemo->WantReturns = true;
    FPromptMemo->Font->Name = L"Segoe UI";
    FPromptMemo->Font->Size = 10;
    FPromptMemo->Hint = L"Type prompt (supports @file and @selection shortcuts). Ctrl+Enter to send.";
    FPromptMemo->ShowHint = true;
    FPromptMemo->Visible = true;
    FPromptMemo->OnKeyDown = OnPromptKeyDown;
    FPromptMemo->OnKeyPress = OnPromptKeyPress;

    // Разделитель между историей и полем ввода
    FInputSplitter = new Vcl::Extctrls::TSplitter(this);
    FInputSplitter->Parent = this;
    FInputSplitter->Align = Vcl::Controls::TAlign::alBottom;
    FInputSplitter->Height = 4;
    FInputSplitter->Visible = true;

    // Панель подтверждения edit_file / patch_file / code fix
    FConfirmPanel = new Vcl::Extctrls::TPanel(this);
    FConfirmPanel->Parent = this;
    FConfirmPanel->Align = Vcl::Controls::TAlign::alBottom;
    FConfirmPanel->Height = 44;
    FConfirmPanel->BevelOuter = Vcl::Controls::bvLowered;
    FConfirmPanel->Padding->SetBounds(8, 6, 8, 6);
    FConfirmPanel->Visible = false;

    FRejectEditButton = new Vcl::Stdctrls::TButton(FConfirmPanel);
    FRejectEditButton->Parent = FConfirmPanel;
    FRejectEditButton->Align = Vcl::Controls::TAlign::alRight;
    FRejectEditButton->AlignWithMargins = true;
    FRejectEditButton->Margins->SetBounds(6, 0, 0, 0);
    FRejectEditButton->Width = 84;
    FRejectEditButton->Caption = L"Reject";
    FRejectEditButton->Visible = true;
    FRejectEditButton->OnClick = OnRejectEditClick;

    FApproveEditButton = new Vcl::Stdctrls::TButton(FConfirmPanel);
    FApproveEditButton->Parent = FConfirmPanel;
    FApproveEditButton->Align = Vcl::Controls::TAlign::alRight;
    FApproveEditButton->AlignWithMargins = true;
    FApproveEditButton->Margins->SetBounds(6, 0, 0, 0);
    FApproveEditButton->Width = 96;
    FApproveEditButton->Caption = L"Apply Edit";
    FApproveEditButton->Visible = true;
    FApproveEditButton->OnClick = OnApproveEditClick;

    FConfirmLabel = new Vcl::Stdctrls::TLabel(FConfirmPanel);
    FConfirmLabel->Parent = FConfirmPanel;
    FConfirmLabel->Align = Vcl::Controls::TAlign::alClient;
    FConfirmLabel->Layout = Vcl::Stdctrls::TTextLayout::tlCenter;
    FConfirmLabel->Font->Style =
        System::Uitypes::TFontStyles() << System::Uitypes::TFontStyle::fsBold;
    FConfirmLabel->Caption = L"Confirm pending file edit?";
    FConfirmLabel->Visible = true;

    // Поле истории диалога и логов агента (TRichEdit)
    FChatHistory = new Vcl::Comctrls::TRichEdit(this);
    FChatHistory->Parent = this;
    FChatHistory->Align = Vcl::Controls::TAlign::alClient;
    FChatHistory->AlignWithMargins = true;
    FChatHistory->Margins->SetBounds(8, 2, 8, 2);
    FChatHistory->ReadOnly = true;
    FChatHistory->ScrollBars = System::Uitypes::TScrollStyle::ssVertical;
    FChatHistory->WordWrap = true;
    FChatHistory->PlainText = false;
    FChatHistory->Font->Name = L"Consolas";
    FChatHistory->Font->Size = 10;
    FChatHistory->Visible = true;
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::SyncOptionControlsFromSettings()
{
    FUpdatingOptionControls = true;

    if (FProfileCombo != nullptr && FProfileCombo->Items->Count >= 2)
    {
        FProfileCombo->ItemIndex = (FSettings.ActiveProfileIndex == 1) ? 1 : 0;
    }
    if (FShowThinkingCheck != nullptr)
    {
        FShowThinkingCheck->Checked = FSettings.ShowThinking;
    }
    if (FReadOnlyCheck != nullptr)
    {
        FReadOnlyCheck->Checked = FSettings.ReadOnlyMode;
    }
    if (FAutoApproveCheck != nullptr)
    {
        FAutoApproveCheck->Checked = FSettings.AutoApproveEdits;
    }

    FUpdatingOptionControls = false;
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::InitializeWelcomeMessages()
{
    if (!FUiBuilt || FChatHistory == nullptr || !HandleAllocated() ||
        Vcl::Forms::GetParentForm(this) == nullptr)
    {
        return;
    }

    if (FTranscriptEntries.empty() && FChatHistory->GetTextLen() == 0)
    {
        AppendLog(L"C++ AI Agent dockable panel initialized (Stage 8: Strata, Diff, Auto-Approve & Web Tools).");
        AppendLog(L"Shortcuts: Ctrl+Enter send | Alt+I inline | @file / @selection in prompt | '?' Quick Guide.");
        AppendLog(
            L"Profile: " + FSettings.GetActiveProfile().Name +
            L" | Endpoint: " + FSettings.ServerUrl +
            L" | Model: " + FSettings.ModelName +
            L" | Web Access: " + (FSettings.EnableWebTools ? L"ON" : L"OFF"));
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::RefreshThemeColors()
{
    if (!FUiBuilt || !HandleAllocated() || !Toolsapi::BorlandIDEServices)
    {
        return;
    }

    Toolsapi::_di_IOTAIDEThemingServices themeServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::IOTAIDEThemingServices),
            reinterpret_cast<void**>(&themeServices)) == S_OK &&
        themeServices)
    {
        themeServices->ApplyTheme(this);

        if (Vcl::Themes::TCustomStyleServices* style = themeServices->GetIDEStyleServices())
        {
            if (FChatHistory != nullptr)
            {
                FChatHistory->Color = style->GetSystemColor(Vcl::Graphics::clWindow);
                FChatHistory->Font->Color = style->GetSystemColor(Vcl::Graphics::clWindowText);
            }
            if (FPromptMemo != nullptr)
            {
                FPromptMemo->Color = style->GetSystemColor(Vcl::Graphics::clWindow);
                FPromptMemo->Font->Color = style->GetSystemColor(Vcl::Graphics::clWindowText);
            }
            if (FConfirmPanel != nullptr)
            {
                FConfirmPanel->Color = style->GetSystemColor(Vcl::Graphics::clBtnFace);
            }
            if (FConfirmLabel != nullptr)
            {
                FConfirmLabel->Font->Color = style->GetSystemColor(Vcl::Graphics::clBtnText);
            }
            if (FActivityPanel != nullptr)
            {
                FActivityPanel->Color = style->GetSystemColor(Vcl::Graphics::clBtnFace);
            }
            if (FOptionsBar != nullptr)
            {
                FOptionsBar->Color = style->GetSystemColor(Vcl::Graphics::clBtnFace);
            }
            if (!FTranscriptEntries.empty())
            {
                RebuildChatTranscript();
            }
            RefreshActivityDisplay();
        }
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::RenderMessageToRichEdit(
    const System::UnicodeString& ASender,
    const System::UnicodeString& AText,
    System::Uitypes::TColor AHeaderColor,
    bool ABoldHeader)
{
    if (FChatHistory == nullptr || Vcl::Forms::GetParentForm(this) == nullptr)
    {
        return;
    }

    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;

    FChatHistory->SelAttributes->Color = AHeaderColor;
    FChatHistory->SelAttributes->Style = ABoldHeader
        ? (System::Uitypes::TFontStyles() << System::Uitypes::TFontStyle::fsBold)
        : System::Uitypes::TFontStyles();
    FChatHistory->SelText = ASender + L":\r\n";

    const System::UnicodeString normalized = NormalizeLineBreaksForRichEdit(AText);
    const System::Uitypes::TColor bodyColor = FChatHistory->Font->Color;

    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;
    FChatHistory->SelAttributes->Color = bodyColor;
    FChatHistory->SelAttributes->Style = System::Uitypes::TFontStyles();
    FChatHistory->SelText = normalized + L"\r\n\r\n";

    if (FChatHistory->HandleAllocated())
    {
        SendMessage(FChatHistory->Handle, WM_VSCROLL, SB_BOTTOM, 0);
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::RenderReasoningToRichEdit(
    const System::UnicodeString& ATitle,
    const System::UnicodeString& AText)
{
    if (FChatHistory == nullptr || Vcl::Forms::GetParentForm(this) == nullptr)
    {
        return;
    }

    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;
    FChatHistory->SelAttributes->Color = Vcl::Graphics::clGray;
    FChatHistory->SelAttributes->Style =
        System::Uitypes::TFontStyles() << System::Uitypes::TFontStyle::fsItalic;
    FChatHistory->SelText = L"[" + ATitle + L"]\r\n";

    const System::UnicodeString normalized = NormalizeLineBreaksForRichEdit(AText);
    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;
    FChatHistory->SelAttributes->Color = Vcl::Graphics::clGray;
    FChatHistory->SelAttributes->Style =
        System::Uitypes::TFontStyles() << System::Uitypes::TFontStyle::fsItalic;
    FChatHistory->SelText = normalized + L"\r\n\r\n";

    if (FChatHistory->HandleAllocated())
    {
        SendMessage(FChatHistory->Handle, WM_VSCROLL, SB_BOTTOM, 0);
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::RenderDiffToRichEdit(
    const System::UnicodeString& ATitle,
    const System::UnicodeString& ADiffText)
{
    if (FChatHistory == nullptr || Vcl::Forms::GetParentForm(this) == nullptr)
    {
        return;
    }

    const COLORREF bgRgb = Vcl::Graphics::ColorToRGB(FChatHistory->Color);
    const int brightness = (GetRValue(bgRgb) * 299 + GetGValue(bgRgb) * 587 + GetBValue(bgRgb) * 114) / 1000;
    const bool isDark = (brightness < 128);

    const System::Uitypes::TColor titleColor =
        isDark ? static_cast<System::Uitypes::TColor>(0x0044C8FF)
               : static_cast<System::Uitypes::TColor>(0x009C5600);
    const System::Uitypes::TColor hunkColor =
        isDark ? static_cast<System::Uitypes::TColor>(0x00E0C860)
               : static_cast<System::Uitypes::TColor>(0x008A5200);
    const System::Uitypes::TColor delColor =
        isDark ? static_cast<System::Uitypes::TColor>(0x007878FF)
               : static_cast<System::Uitypes::TColor>(0x001818B8);
    const System::Uitypes::TColor addColor =
        isDark ? static_cast<System::Uitypes::TColor>(0x007CE07C)
               : static_cast<System::Uitypes::TColor>(0x001B7A1B);
    const System::Uitypes::TColor ctxColor = FChatHistory->Font->Color;

    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;
    FChatHistory->SelAttributes->Color = titleColor;
    FChatHistory->SelAttributes->Style =
        System::Uitypes::TFontStyles() << System::Uitypes::TFontStyle::fsBold;
    FChatHistory->SelText = ATitle + L":\r\n";

    std::unique_ptr<System::Classes::TStringList> lines(new System::Classes::TStringList());
    lines->Text = ADiffText;

    for (int i = 0; i < lines->Count; ++i)
    {
        const System::UnicodeString line = lines->Strings[i];
        System::Uitypes::TColor lineColor = ctxColor;
        System::Uitypes::TFontStyles lineStyle;

        if (line.Pos(L"--- ") == 1 || line.Pos(L"+++ ") == 1)
        {
            lineColor = Vcl::Graphics::clGray;
            lineStyle << System::Uitypes::TFontStyle::fsBold;
        }
        else if (line.Pos(L"@@") == 1)
        {
            lineColor = hunkColor;
            lineStyle << System::Uitypes::TFontStyle::fsBold;
        }
        else if (line.Length() >= 1 && line[1] == L'-')
        {
            lineColor = delColor;
        }
        else if (line.Length() >= 1 && line[1] == L'+')
        {
            lineColor = addColor;
        }

        FChatHistory->SelStart = FChatHistory->GetTextLen();
        FChatHistory->SelLength = 0;
        FChatHistory->SelAttributes->Color = lineColor;
        FChatHistory->SelAttributes->Style = lineStyle;
        FChatHistory->SelText = line + L"\r\n";
    }

    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;
    FChatHistory->SelAttributes->Color = ctxColor;
    FChatHistory->SelAttributes->Style = System::Uitypes::TFontStyles();
    FChatHistory->SelText = L"\r\n";

    if (FChatHistory->HandleAllocated())
    {
        SendMessage(FChatHistory->Handle, WM_VSCROLL, SB_BOTTOM, 0);
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::RenderLogToRichEdit(const System::UnicodeString& AText)
{
    if (FChatHistory == nullptr || Vcl::Forms::GetParentForm(this) == nullptr)
    {
        return;
    }

    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;
    FChatHistory->SelAttributes->Color = Vcl::Graphics::clGray;
    FChatHistory->SelAttributes->Style = System::Uitypes::TFontStyles();
    FChatHistory->SelText = L"[Log] " + AText + L"\r\n";

    if (FChatHistory->HandleAllocated())
    {
        SendMessage(FChatHistory->Handle, WM_VSCROLL, SB_BOTTOM, 0);
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::RebuildChatTranscript()
{
    if (FChatHistory == nullptr || Vcl::Forms::GetParentForm(this) == nullptr)
    {
        return;
    }

    struct TRichEditRedrawGuard
    {
        HWND Handle;
        explicit TRichEditRedrawGuard(HWND AHandle)
            : Handle(AHandle)
        {
            if (Handle != nullptr)
            {
                SendMessage(Handle, WM_SETREDRAW, FALSE, 0);
            }
        }
        ~TRichEditRedrawGuard()
        {
            if (Handle != nullptr)
            {
                SendMessage(Handle, WM_SETREDRAW, TRUE, 0);
                InvalidateRect(Handle, nullptr, TRUE);
                SendMessage(Handle, WM_VSCROLL, SB_BOTTOM, 0);
            }
        }
    };

    const HWND richHandle = FChatHistory->HandleAllocated() ? FChatHistory->Handle : nullptr;
    TRichEditRedrawGuard redrawGuard(richHandle);

    FChatHistory->Clear();
    FAssistantHeaderPrinted = false;
    FReasoningHeaderPrinted = false;

    for (const TTranscriptEntry& entry : FTranscriptEntries)
    {
        switch (entry.Kind)
        {
            case TTranscriptEntryKind::Message:
                RenderMessageToRichEdit(entry.Title, entry.Body, entry.HeaderColor, entry.BoldHeader);
                break;
            case TTranscriptEntryKind::Reasoning:
                if (FSettings.ShowThinking)
                {
                    RenderReasoningToRichEdit(entry.Title, entry.Body);
                }
                break;
            case TTranscriptEntryKind::Diff:
                RenderDiffToRichEdit(entry.Title, entry.Body);
                break;
            case TTranscriptEntryKind::Log:
                RenderLogToRichEdit(entry.Body);
                break;
        }
    }

    if (!FActiveReasoningBuffer.IsEmpty() && FSettings.ShowThinking)
    {
        EnsureReasoningHeader();
        FChatHistory->SelStart = FChatHistory->GetTextLen();
        FChatHistory->SelLength = 0;
        FChatHistory->SelAttributes->Color = Vcl::Graphics::clGray;
        FChatHistory->SelAttributes->Style =
            System::Uitypes::TFontStyles() << System::Uitypes::TFontStyle::fsItalic;
        FChatHistory->SelText = NormalizeLineBreaksForRichEdit(FActiveReasoningBuffer);
    }

    if (!FActiveAssistantBuffer.IsEmpty())
    {
        EnsureAssistantHeader();
        FChatHistory->SelStart = FChatHistory->GetTextLen();
        FChatHistory->SelLength = 0;
        FChatHistory->SelAttributes->Color = FChatHistory->Font->Color;
        FChatHistory->SelAttributes->Style = System::Uitypes::TFontStyles();
        FChatHistory->SelText = NormalizeLineBreaksForRichEdit(FActiveAssistantBuffer);
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::AppendMessage(
    const System::UnicodeString& ASender,
    const System::UnicodeString& AText,
    System::Uitypes::TColor AHeaderColor,
    bool ABoldHeader)
{
    TTranscriptEntry entry;
    entry.Kind = TTranscriptEntryKind::Message;
    entry.Title = ASender;
    entry.Body = AText;
    entry.HeaderColor = AHeaderColor;
    entry.BoldHeader = ABoldHeader;
    FTranscriptEntries.push_back(entry);

    RenderMessageToRichEdit(ASender, AText, AHeaderColor, ABoldHeader);
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::AppendDiffMessage(
    const System::UnicodeString& ATitle,
    const System::UnicodeString& ADiffText)
{
    TTranscriptEntry entry;
    entry.Kind = TTranscriptEntryKind::Diff;
    entry.Title = ATitle;
    entry.Body = ADiffText;
    FTranscriptEntries.push_back(entry);

    RenderDiffToRichEdit(ATitle, ADiffText);
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::AppendLog(const System::UnicodeString& AText)
{
    TTranscriptEntry entry;
    entry.Kind = TTranscriptEntryKind::Log;
    entry.Body = AText;
    FTranscriptEntries.push_back(entry);

    RenderLogToRichEdit(AText);
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::EnsureAssistantHeader()
{
    if (FChatHistory == nullptr || Vcl::Forms::GetParentForm(this) == nullptr || FAssistantHeaderPrinted)
    {
        return;
    }

    if (FReasoningHeaderPrinted)
    {
        FChatHistory->SelStart = FChatHistory->GetTextLen();
        FChatHistory->SelLength = 0;
        FChatHistory->SelAttributes->Color = FChatHistory->Font->Color;
        FChatHistory->SelAttributes->Style = System::Uitypes::TFontStyles();
        FChatHistory->SelText = L"\r\n";
    }

    FAssistantHeaderPrinted = true;
    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;
    FChatHistory->SelAttributes->Color = static_cast<System::Uitypes::TColor>(0x00499C54);
    FChatHistory->SelAttributes->Style =
        System::Uitypes::TFontStyles() << System::Uitypes::TFontStyle::fsBold;
    FChatHistory->SelText = L"Assistant:\r\n";

    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;
    FChatHistory->SelAttributes->Color = FChatHistory->Font->Color;
    FChatHistory->SelAttributes->Style = System::Uitypes::TFontStyles();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::EnsureReasoningHeader()
{
    if (FChatHistory == nullptr || Vcl::Forms::GetParentForm(this) == nullptr ||
        FReasoningHeaderPrinted || !FSettings.ShowThinking)
    {
        return;
    }

    FReasoningHeaderPrinted = true;
    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;
    FChatHistory->SelAttributes->Color = Vcl::Graphics::clGray;
    FChatHistory->SelAttributes->Style =
        System::Uitypes::TFontStyles() << System::Uitypes::TFontStyle::fsItalic;
    FChatHistory->SelText = L"[Thinking]\r\n";
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::AppendVisibleStreamChunk(const System::UnicodeString& AChunk)
{
    if (AChunk.IsEmpty())
    {
        return;
    }

    FActiveAssistantBuffer += AChunk;

    if (FChatHistory == nullptr || Vcl::Forms::GetParentForm(this) == nullptr)
    {
        return;
    }

    EnsureAssistantHeader();

    const System::UnicodeString normalized = NormalizeLineBreaksForRichEdit(AChunk);
    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;
    FChatHistory->SelAttributes->Color = FChatHistory->Font->Color;
    FChatHistory->SelAttributes->Style = System::Uitypes::TFontStyles();
    FChatHistory->SelText = normalized;

    if (FChatHistory->HandleAllocated())
    {
        SendMessage(FChatHistory->Handle, WM_VSCROLL, SB_BOTTOM, 0);
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::AppendReasoningDelta(
    const System::UnicodeString& ADelta,
    const System::UnicodeString& APhasePrefix)
{
    if (ADelta.IsEmpty())
    {
        return;
    }

    FActiveReasoningBuffer += ADelta;
    FCurrentChatReasoningChars += ADelta.Length();

    if (!APhasePrefix.IsEmpty())
    {
        const unsigned __int64 now = GetTickCount64();
        if (FLastChatReasoningTick == 0 || (now - FLastChatReasoningTick) >= 250)
        {
            FLastChatReasoningTick = now;
            SetActivityIndicator(
                APhasePrefix + L" · Thinking (" +
                System::Sysutils::IntToStr(FCurrentChatReasoningChars) + L" ch)...",
                true);
        }
    }

    if (!FSettings.ShowThinking || FChatHistory == nullptr || Vcl::Forms::GetParentForm(this) == nullptr)
    {
        return;
    }

    EnsureReasoningHeader();

    const System::UnicodeString normalized = NormalizeLineBreaksForRichEdit(ADelta);
    FChatHistory->SelStart = FChatHistory->GetTextLen();
    FChatHistory->SelLength = 0;
    FChatHistory->SelAttributes->Color = Vcl::Graphics::clGray;
    FChatHistory->SelAttributes->Style =
        System::Uitypes::TFontStyles() << System::Uitypes::TFontStyle::fsItalic;
    FChatHistory->SelText = normalized;

    if (FChatHistory->HandleAllocated())
    {
        SendMessage(FChatHistory->Handle, WM_VSCROLL, SB_BOTTOM, 0);
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::AppendStreamDelta(
    const System::UnicodeString& ADelta,
    const System::UnicodeString& APhasePrefix)
{
    if (ADelta.IsEmpty())
    {
        return;
    }

    const std::wstring combined =
        std::wstring(FStreamTagCarry.c_str()) + std::wstring(ADelta.c_str());
    FStreamTagCarry = L"";

    size_t pos = 0;
    while (pos < combined.size())
    {
        if (!FInsideThinkTag)
        {
            const size_t openPos = FindCaseInsensitive(combined, L"<think>", pos);
            if (openPos != std::wstring::npos)
            {
                if (openPos > pos)
                {
                    AppendVisibleStreamChunk(System::UnicodeString(
                        combined.c_str() + pos,
                        static_cast<int>(openPos - pos)));
                }
                FInsideThinkTag = true;
                pos = openPos + 7;
            }
            else
            {
                const std::wstring tail = combined.substr(pos);
                const size_t overlap = ComputeTagCarryOverlap(tail, L"<think>");
                const size_t safeLen = tail.size() - overlap;
                if (safeLen > 0)
                {
                    AppendVisibleStreamChunk(System::UnicodeString(
                        tail.c_str(),
                        static_cast<int>(safeLen)));
                }
                if (overlap > 0)
                {
                    FStreamTagCarry = System::UnicodeString(
                        tail.c_str() + safeLen,
                        static_cast<int>(overlap));
                }
                break;
            }
        }
        else
        {
            const size_t closePos = FindCaseInsensitive(combined, L"</think>", pos);
            if (closePos != std::wstring::npos)
            {
                if (closePos > pos)
                {
                    AppendReasoningDelta(
                        System::UnicodeString(
                            combined.c_str() + pos,
                            static_cast<int>(closePos - pos)),
                        APhasePrefix);
                }
                FInsideThinkTag = false;
                pos = closePos + 8;
            }
            else
            {
                const std::wstring tail = combined.substr(pos);
                const size_t overlap = ComputeTagCarryOverlap(tail, L"</think>");
                const size_t safeLen = tail.size() - overlap;
                if (safeLen > 0)
                {
                    AppendReasoningDelta(
                        System::UnicodeString(
                            tail.c_str(),
                            static_cast<int>(safeLen)),
                        APhasePrefix);
                }
                if (overlap > 0)
                {
                    FStreamTagCarry = System::UnicodeString(
                        tail.c_str() + safeLen,
                        static_cast<int>(overlap));
                }
                break;
            }
        }
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::FinishStreamBlock()
{
    if (!FStreamTagCarry.IsEmpty())
    {
        if (FInsideThinkTag)
        {
            AppendReasoningDelta(FStreamTagCarry, L"");
        }
        else
        {
            AppendVisibleStreamChunk(FStreamTagCarry);
        }
        FStreamTagCarry = L"";
    }
    FInsideThinkTag = false;

    if (!FActiveReasoningBuffer.Trim().IsEmpty())
    {
        TTranscriptEntry thinkEntry;
        thinkEntry.Kind = TTranscriptEntryKind::Reasoning;
        thinkEntry.Title = L"Thinking";
        thinkEntry.Body = FActiveReasoningBuffer.Trim();
        thinkEntry.HeaderColor = Vcl::Graphics::clGray;
        thinkEntry.BoldHeader = false;
        FTranscriptEntries.push_back(thinkEntry);
    }

    if (!FActiveAssistantBuffer.Trim().IsEmpty())
    {
        TTranscriptEntry msgEntry;
        msgEntry.Kind = TTranscriptEntryKind::Message;
        msgEntry.Title = L"Assistant";
        msgEntry.Body = FActiveAssistantBuffer.Trim();
        msgEntry.HeaderColor = static_cast<System::Uitypes::TColor>(0x00499C54);
        msgEntry.BoldHeader = true;
        FTranscriptEntries.push_back(msgEntry);
    }

    FActiveReasoningBuffer = L"";
    FActiveAssistantBuffer = L"";
    FCurrentChatReasoningChars = 0;
    FLastChatReasoningTick = 0;

    if ((FAssistantHeaderPrinted || FReasoningHeaderPrinted) &&
        FChatHistory != nullptr &&
        Vcl::Forms::GetParentForm(this) != nullptr)
    {
        FAssistantHeaderPrinted = false;
        FReasoningHeaderPrinted = false;
        FChatHistory->SelStart = FChatHistory->GetTextLen();
        FChatHistory->SelLength = 0;
        FChatHistory->SelAttributes->Color = FChatHistory->Font->Color;
        FChatHistory->SelAttributes->Style = System::Uitypes::TFontStyles();
        FChatHistory->SelText = L"\r\n\r\n";

        if (FChatHistory->HandleAllocated())
        {
            SendMessage(FChatHistory->Handle, WM_VSCROLL, SB_BOTTOM, 0);
        }
    }
    else
    {
        FAssistantHeaderPrinted = false;
        FReasoningHeaderPrinted = false;
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::ShowPendingEditConfirmation(const TPendingFileEdit& APendingEdit)
{
    const System::UnicodeString fileName = System::Sysutils::ExtractFileName(APendingEdit.FilePath);
    const System::UnicodeString diffTitle =
        (APendingEdit.StartLine > 0 && APendingEdit.EndLine >= APendingEdit.StartLine)
            ? (L"Proposed Patch Diff: " + fileName + L" (" +
               System::Sysutils::IntToStr(APendingEdit.StartLine) + L".." +
               System::Sysutils::IntToStr(APendingEdit.EndLine) + L")")
            : (L"Proposed Edit Diff: " + fileName);

    const System::UnicodeString diffBody =
        APendingEdit.DiffPreview.IsEmpty()
            ? L"(No line diff available)"
            : APendingEdit.DiffPreview;
    AppendDiffMessage(diffTitle, diffBody);

    if (FConfirmPanel == nullptr)
    {
        return;
    }

    if (FConfirmLabel != nullptr)
    {
        if (FSettings.ReadOnlyMode)
        {
            FConfirmLabel->Caption =
                L"Read-Only active: reject edit to " + fileName;
        }
        else if (APendingEdit.StartLine > 0 && APendingEdit.EndLine >= APendingEdit.StartLine)
        {
            FConfirmLabel->Caption =
                L"Apply patch to " + fileName +
                L" (lines " + System::Sysutils::IntToStr(APendingEdit.StartLine) +
                L".." + System::Sysutils::IntToStr(APendingEdit.EndLine) + L")?";
        }
        else
        {
            FConfirmLabel->Caption =
                L"Approve edit to " + fileName +
                L" (" + System::Sysutils::IntToStr(APendingEdit.OldLineCount) +
                L" -> " + System::Sysutils::IntToStr(APendingEdit.NewLineCount) + L" lines)?";
        }
        FConfirmLabel->Hint = APendingEdit.FilePath;
    }

    if (FApproveEditButton != nullptr)
    {
        FApproveEditButton->Enabled = !FSettings.ReadOnlyMode;
    }

    FConfirmPanel->Visible = true;
    if (FInputSplitter != nullptr)
    {
        FConfirmPanel->Top = FInputSplitter->Top - FConfirmPanel->Height;
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::ShowPendingCodeFixConfirmation(const TPendingCodeFix& APendingFix)
{
    if (FConfirmPanel == nullptr)
    {
        return;
    }

    const System::UnicodeString fileName = System::Sysutils::ExtractFileName(APendingFix.FilePath);
    if (FConfirmLabel != nullptr)
    {
        if (FSettings.ReadOnlyMode)
        {
            FConfirmLabel->Caption =
                L"Read-Only active: Apply Edit disabled for " + fileName;
        }
        else
        {
            FConfirmLabel->Caption =
                L"Apply fix to " + fileName +
                L" (lines " + System::Sysutils::IntToStr(APendingFix.StartLine) +
                L".." + System::Sysutils::IntToStr(APendingFix.EndLine) + L")?";
        }
        FConfirmLabel->Hint = APendingFix.FilePath;
    }

    if (FApproveEditButton != nullptr)
    {
        FApproveEditButton->Enabled = !FSettings.ReadOnlyMode;
    }

    FConfirmPanel->Visible = true;
    if (FInputSplitter != nullptr)
    {
        FConfirmPanel->Top = FInputSplitter->Top - FConfirmPanel->Height;
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::HidePendingEditConfirmation()
{
    if (FConfirmPanel != nullptr)
    {
        FConfirmPanel->Visible = false;
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::InjectEditorContext(
    const System::UnicodeString& AHeader,
    const System::UnicodeString& ABody)
{
    AppendMessage(AHeader, ABody, static_cast<System::Uitypes::TColor>(0x002B8A3E));

    TLLMMessage ctxMsg;
    ctxMsg.Role = L"user";
    ctxMsg.Content = AHeader + L"\r\n" + ABody;
    FConversationHistory.push_back(ctxMsg);
    FocusPromptInput();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::RefreshActivityDisplay()
{
    if (FActivityLabel == nullptr)
    {
        return;
    }

    System::Uitypes::TColor bgColor = Vcl::Graphics::clBtnFace;
    System::Uitypes::TColor idleTextColor = Vcl::Graphics::clBtnText;

    if (Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAIDEThemingServices themeServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAIDEThemingServices),
                reinterpret_cast<void**>(&themeServices)) == S_OK &&
            themeServices)
        {
            if (Vcl::Themes::TCustomStyleServices* style = themeServices->GetIDEStyleServices())
            {
                bgColor = style->GetSystemColor(Vcl::Graphics::clBtnFace);
                idleTextColor = style->GetSystemColor(Vcl::Graphics::clBtnText);
            }
        }
    }

    const COLORREF rgb = Vcl::Graphics::ColorToRGB(bgColor);
    const int brightness = (GetRValue(rgb) * 299 + GetGValue(rgb) * 587 + GetBValue(rgb) * 114) / 1000;
    const bool isDark = (brightness < 128);

    const System::UnicodeString phase =
        FActivityPhaseText.IsEmpty() ? System::UnicodeString(L"Ready") : FActivityPhaseText;

    if (FActivityActive)
    {
        static const wchar_t* kSpinners[4] = { L"[|]", L"[/]", L"[-]", L"[\\]" };
        const wchar_t* spin = kSpinners[FActivitySpinnerIndex % 4];
        const unsigned __int64 elapsedMs =
            (FActivityStartTick > 0) ? (GetTickCount64() - FActivityStartTick) : 0;
        const System::UnicodeString elapsedStr =
            System::Sysutils::FormatFloat(L"0.0", static_cast<double>(elapsedMs) / 1000.0);

        FActivityLabel->Caption = System::UnicodeString(spin) + L" " + phase + L" (" + elapsedStr + L"s)";
        FActivityLabel->Hint = FActivityLabel->Caption;
        FActivityLabel->Font->Style =
            System::Uitypes::TFontStyles() << System::Uitypes::TFontStyle::fsBold;
        FActivityLabel->Font->Color =
            isDark ? static_cast<System::Uitypes::TColor>(0x0044C8FF)
                   : static_cast<System::Uitypes::TColor>(0x00C45A00);
    }
    else
    {
        FActivityLabel->Caption = phase;
        FActivityLabel->Hint = phase;
        FActivityLabel->Font->Style = System::Uitypes::TFontStyles();
        if ((FAgent && FAgent->HasPendingEdit()) || FHasPendingCodeFix)
        {
            FActivityLabel->Font->Style =
                System::Uitypes::TFontStyles() << System::Uitypes::TFontStyle::fsBold;
            FActivityLabel->Font->Color =
                isDark ? static_cast<System::Uitypes::TColor>(0x0044C8FF)
                       : static_cast<System::Uitypes::TColor>(0x000066CC);
        }
        else
        {
            FActivityLabel->Font->Color = idleTextColor;
        }
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::SetActivityIndicator(
    const System::UnicodeString& APhaseText,
    bool AActive)
{
    FActivityPhaseText = APhaseText.IsEmpty() ? System::UnicodeString(L"Ready") : APhaseText;

    if (AActive)
    {
        if (!FActivityActive)
        {
            FActivityStartTick = GetTickCount64();
            FActivitySpinnerIndex = 0;
            FActivityProgressPos = 10;
        }
        FActivityActive = true;
        if (FActivityProgress != nullptr)
        {
            FActivityProgress->Position = FActivityProgressPos;
            FActivityProgress->Visible = true;
        }
        if (FActivityTimer != nullptr)
        {
            FActivityTimer->Enabled = true;
        }
    }
    else
    {
        FActivityActive = false;
        if (FActivityTimer != nullptr)
        {
            FActivityTimer->Enabled = false;
        }
        if (FActivityProgress != nullptr)
        {
            FActivityProgress->Visible = false;
            FActivityProgress->Position = 0;
        }
    }

    RefreshActivityDisplay();
    if (FActivityPanel != nullptr && FActivityPanel->HandleAllocated())
    {
        FActivityPanel->Update();
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnActivityTimer(System::TObject* /*Sender*/)
{
    if (!FActivityActive)
    {
        if (FActivityTimer != nullptr)
        {
            FActivityTimer->Enabled = false;
        }
        return;
    }

    FActivitySpinnerIndex = (FActivitySpinnerIndex + 1) % 4;
    FActivityProgressPos += 8;
    if (FActivityProgressPos > 100)
    {
        FActivityProgressPos = 4;
    }
    if (FActivityProgress != nullptr)
    {
        FActivityProgress->Position = FActivityProgressPos;
    }
    RefreshActivityDisplay();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::UpdateStatusBar()
{
    if (FStatusLabel == nullptr)
    {
        return;
    }

    const System::UnicodeString modeText =
        (GetCurrentMode() == TAgentMode::Agent) ? L"Agent" : L"Chat";
    const System::UnicodeString profileName = FSettings.GetActiveProfile().Name;
    const System::UnicodeString roTag = FSettings.ReadOnlyMode ? L"RO · " : L"";
    const System::UnicodeString autoTag =
        (!FSettings.ReadOnlyMode && FSettings.AutoApproveEdits) ? L"Auto · " : L"";
    const System::UnicodeString webTag = FSettings.EnableWebTools ? L"Web · " : L"";

    System::UnicodeString prefix;
    if (FHasPendingCodeFix)
    {
        prefix = L"Confirm · ";
    }
    else if (FAgent && FAgent->IsRunning() && FAgent->HasPendingEdit())
    {
        prefix = L"Confirm · ";
    }

    FStatusLabel->Caption =
        prefix + roTag + autoTag + webTag + profileName + L" · " + modeText + L" · " + FSettings.ModelName;
    FStatusLabel->Hint = FSettings.ServerUrl + L" (Ctrl+Enter to send)";
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::UpdateControlStates()
{
    const bool busy = FIsGenerating || (FAgent && FAgent->IsRunning()) || FHasPendingCodeFix;
    const bool hasBuildDiags = (FErrorFixer && FErrorFixer->HasDiagnostics());

    if (FSendButton != nullptr)
    {
        FSendButton->Enabled = !busy;
    }
    if (FStopButton != nullptr)
    {
        FStopButton->Enabled = busy;
    }
    if (FFixErrorsButton != nullptr)
    {
        FFixErrorsButton->Enabled = !busy && hasBuildDiags;
        if (hasBuildDiags && FErrorFixer)
        {
            const int totalIssues =
                FErrorFixer->GetErrorCount() + FErrorFixer->GetWarningCount();
            FFixErrorsButton->Caption =
                (totalIssues > 0)
                    ? (L"Fix (" + System::Sysutils::IntToStr(totalIssues) + L")")
                    : System::UnicodeString(L"Fix Build");
            FFixErrorsButton->Hint = FErrorFixer->GetSummaryBadgeText();
        }
        else
        {
            FFixErrorsButton->Caption = L"Fix Build";
            FFixErrorsButton->Hint =
                L"Analyze and fix compiler errors/warnings from the last build";
        }
    }
    if (FModeCombo != nullptr)
    {
        FModeCombo->Enabled = !busy;
    }
    if (FProfileCombo != nullptr)
    {
        FProfileCombo->Enabled = !busy;
    }
    if (FClearButton != nullptr)
    {
        FClearButton->Enabled = !busy;
    }
    if (FReadOnlyCheck != nullptr)
    {
        FReadOnlyCheck->Enabled = !busy;
    }
    if (FAutoApproveCheck != nullptr)
    {
        FAutoApproveCheck->Enabled = !busy && !FSettings.ReadOnlyMode;
    }
    if (FCompactButton != nullptr)
    {
        FCompactButton->Enabled = !busy && (FConversationHistory.size() > 4);
    }
    if (FApproveEditButton != nullptr && FConfirmPanel != nullptr && FConfirmPanel->Visible)
    {
        FApproveEditButton->Enabled = !FSettings.ReadOnlyMode;
    }
}
//---------------------------------------------------------------------------

int __fastcall TAgentChatPanel::EstimateChatPromptTokens(const std::vector<TLLMMessage>& AHistory) const
{
    int total = 0;
    if (!FSettings.SystemPrompt.Trim().IsEmpty())
    {
        total += 4 + TAgentLLMClient::EstimateTokens(FSettings.SystemPrompt);
    }
    total += TAgentLLMClient::EstimateMessagesTokens(AHistory);
    return total;
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::UpdateContextMeter()
{
    if (FCompactButton == nullptr)
    {
        return;
    }

    const int limit = (FSettings.ContextLimitTokens > 0) ? FSettings.ContextLimitTokens : 32768;
    const int used = (FLastKnownAgentTokens >= 0)
        ? FLastKnownAgentTokens
        : EstimateChatPromptTokens(FConversationHistory);
    const int pct = (limit > 0) ? std::min(999, (used * 100) / limit) : 0;

    FCompactButton->Caption =
        L"Ctx: " + FormatTokenCountK(used) + L"/" + FormatTokenCountK(limit);
    FCompactButton->Hint =
        L"Estimated context usage: ~" + System::Sysutils::IntToStr(used) + L" / " +
        System::Sysutils::IntToStr(limit) + L" tokens (" +
        System::Sysutils::IntToStr(pct) + L"%). Click to compact conversation history.";
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::CompactConversationHistory(bool AAutomatic)
{
    if (FConversationHistory.size() <= 4)
    {
        if (!AAutomatic)
        {
            AppendLog(L"[Context] Nothing to compact (4 or fewer messages in history).");
        }
        return;
    }

    const int beforeTokens = EstimateChatPromptTokens(FConversationHistory);
    size_t tailStart = FConversationHistory.size() - 4;
    // Желательно, чтобы сохранённый хвост начинался с сообщения user
    while (tailStart < FConversationHistory.size() &&
           FConversationHistory[tailStart].Role != L"user")
    {
        ++tailStart;
    }

    if (tailStart <= 1)
    {
        if (!AAutomatic)
        {
            AppendLog(L"[Context] History is already compact.");
        }
        return;
    }

    System::UnicodeString digest =
        L"[Compacted chat context: summarized " +
        System::Sysutils::IntToStr(static_cast<int>(tailStart)) +
        L" earlier messages]\r\nSummary:";

    const int maxDigestLines = 12;
    int added = 0;
    for (size_t i = 0; i < tailStart && added < maxDigestLines; ++i)
    {
        const TLLMMessage& msg = FConversationHistory[i];
        System::UnicodeString snippet = msg.Content.Trim();
        snippet = System::Sysutils::StringReplace(
            snippet, L"\r", L" ",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
        snippet = System::Sysutils::StringReplace(
            snippet, L"\n", L" ",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
        if (snippet.Length() > 180)
        {
            snippet = snippet.SubString(1, 180) + L"...";
        }
        digest += L"\r\n- " + msg.Role + L": " + snippet;
        ++added;
    }

    std::vector<TLLMMessage> compacted;
    TLLMMessage summaryMsg;
    summaryMsg.Role = L"assistant";
    summaryMsg.Content = digest;
    compacted.push_back(summaryMsg);

    for (size_t i = tailStart; i < FConversationHistory.size(); ++i)
    {
        compacted.push_back(FConversationHistory[i]);
    }

    FConversationHistory.swap(compacted);
    const int afterTokens = EstimateChatPromptTokens(FConversationHistory);
    UpdateContextMeter();
    UpdateControlStates();

    AppendLog(
        System::UnicodeString(
            AAutomatic
                ? L"[Context] Auto-compacted chat history: ~"
                : L"[Context] Compacted chat history: ~") +
        System::Sysutils::IntToStr(beforeTokens) + L" -> ~" +
        System::Sysutils::IntToStr(afterTokens) + L" tokens.");
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TAgentChatPanel::ExpandPromptShortcuts(
    const System::UnicodeString& ARawPrompt)
{
    const bool wantFile = ContainsPromptShortcut(ARawPrompt, L"@file");
    const bool wantSelection = ContainsPromptShortcut(ARawPrompt, L"@selection");
    if (!wantFile && !wantSelection)
    {
        return ARawPrompt;
    }

    const TEditorContext ctx = TEditorHelper::CaptureActiveContext(40, 20);
    if (!ctx.IsValid || ctx.FilePath.Trim().IsEmpty())
    {
        AppendLog(L"[Context] @file/@selection requested, but no active source editor is open.");
        return ARawPrompt;
    }

    System::UnicodeString extra;
    if (wantSelection)
    {
        if (ctx.HasSelection && !ctx.SelectedText.Trim().IsEmpty())
        {
            extra +=
                L"\r\n\r\n[@selection from " + ctx.FilePath +
                L" (cursor line " + System::Sysutils::IntToStr(ctx.CursorLine) + L")]:\r\n"
                L"```\r\n" + ctx.SelectedText + L"\r\n```";
        }
        else if (!ctx.SurroundingSnippet.Trim().IsEmpty())
        {
            extra +=
                L"\r\n\r\n[@selection empty; context near " + ctx.FilePath +
                L":" + System::Sysutils::IntToStr(ctx.CursorLine) + L"]:\r\n"
                L"```\r\n" + ctx.SurroundingSnippet + L"\r\n```";
        }
    }

    if (wantFile)
    {
        System::UnicodeString fileText;
        bool fromOpenBuffer = false;
        if (TEditorHelper::ReadFileOrBuffer(ctx.FilePath, fileText, fromOpenBuffer))
        {
            const int kMaxFileChars = 24000;
            bool truncated = false;
            if (fileText.Length() > kMaxFileChars)
            {
                fileText = fileText.SubString(1, kMaxFileChars);
                truncated = true;
            }
            extra +=
                L"\r\n\r\n[@file: " + ctx.FilePath +
                L" (line " + System::Sysutils::IntToStr(ctx.CursorLine) +
                (fromOpenBuffer ? L", editor buffer" : L", disk") +
                (truncated ? L", truncated to 24000 chars" : L"") + L")]:\r\n"
                L"```\r\n" + fileText + L"\r\n```";
        }
        else
        {
            AppendLog(L"[Context] Failed to read active file for @file: " + ctx.FilePath);
        }
    }

    return ARawPrompt + extra;
}
//---------------------------------------------------------------------------

TAgentMode __fastcall TAgentChatPanel::GetCurrentMode() const
{
    if (FControlsInitialized && FModeCombo != nullptr && FModeCombo->HandleAllocated())
    {
        return (FModeCombo->ItemIndex == 1) ? TAgentMode::Agent : TAgentMode::Chat;
    }
    return FSettings.DefaultMode;
}
//---------------------------------------------------------------------------

const TAgentSettings& __fastcall TAgentChatPanel::GetSettings() const
{
    return FSettings;
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::FocusPromptInput()
{
    if (FPromptMemo != nullptr && FPromptMemo->CanFocus())
    {
        FPromptMemo->SetFocus();
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::StartAutonomousPrompt(
    const System::UnicodeString& ADisplaySender,
    const System::UnicodeString& ADisplayText,
    const System::UnicodeString& AAgentPrompt,
    bool ASwitchComboToAgent)
{
    if (!FAgent)
    {
        return;
    }

    if (ASwitchComboToAgent && FControlsInitialized && FModeCombo != nullptr)
    {
        FUpdatingOptionControls = true;
        FModeCombo->ItemIndex = 1;
        FUpdatingOptionControls = false;
        FSettings.DefaultMode = TAgentMode::Agent;
    }

    AppendMessage(ADisplaySender, ADisplayText, static_cast<System::Uitypes::TColor>(0x00D48A3B));

    FIsGenerating = true;
    FAssistantHeaderPrinted = false;
    FReasoningHeaderPrinted = false;
    FInsideThinkTag = false;
    FStreamTagCarry = L"";
    FActiveAssistantBuffer = L"";
    FActiveReasoningBuffer = L"";
    FCurrentChatReasoningChars = 0;
    FLastChatReasoningTick = 0;
    FLastKnownAgentTokens = -1;
    FHasPendingCodeFix = false;
    HidePendingEditConfirmation();

    TLLMMessage userMsg;
    userMsg.Role = L"user";
    userMsg.Content = AAgentPrompt;
    std::vector<TLLMMessage> contextBeforePrompt = FConversationHistory;
    FConversationHistory.push_back(userMsg);
    UpdateContextMeter();

    TAgentCallbacks agentCb;
    agentCb.OnStepStarted = [this](int /*step*/, int /*maxSteps*/) {
        FinishStreamBlock();
        UpdateStatusBar();
        UpdateControlStates();
    };

    agentCb.OnTextDelta = [this](const System::UnicodeString& delta) {
        AppendStreamDelta(delta, L"");
    };

    agentCb.OnReasoningDelta = [this](const System::UnicodeString& deltaReasoning) {
        AppendReasoningDelta(deltaReasoning, L"");
    };

    agentCb.OnContextTokensChanged = [this](int estimatedTokens, int /*limitTokens*/) {
        FLastKnownAgentTokens = estimatedTokens;
        UpdateContextMeter();
    };

    agentCb.OnLog = [this](const System::UnicodeString& text) {
        FinishStreamBlock();
        AppendLog(text);
    };

    agentCb.OnMessage = [this](const System::UnicodeString& title,
                               const System::UnicodeString& body,
                               System::Uitypes::TColor color) {
        FinishStreamBlock();
        AppendMessage(title, body, color);
    };

    agentCb.OnDiff = [this](const System::UnicodeString& title,
                            const System::UnicodeString& diffText) {
        FinishStreamBlock();
        AppendDiffMessage(title, diffText);
    };

    agentCb.OnEditConfirmationRequired = [this](const TPendingFileEdit& pending) {
        FinishStreamBlock();
        ShowPendingEditConfirmation(pending);
        SetActivityIndicator(L"Waiting for Apply Edit / Reject", false);
        UpdateStatusBar();
        UpdateControlStates();
    };

    agentCb.OnActivityChanged = [this](const System::UnicodeString& phaseText, bool active) {
        SetActivityIndicator(phaseText, active);
    };

    agentCb.OnFinished = [this](bool /*success*/, bool cancelled, const System::UnicodeString& summary) {
        FinishStreamBlock();
        HidePendingEditConfirmation();
        if (!summary.IsEmpty())
        {
            AppendLog(summary);
        }
        if (FAgent && !FAgent->GetFinalAssistantReply().IsEmpty())
        {
            TLLMMessage assistantMsg;
            assistantMsg.Role = L"assistant";
            assistantMsg.Content = FAgent->GetFinalAssistantReply();
            FConversationHistory.push_back(assistantMsg);
        }
        FLastKnownAgentTokens = -1;
        FIsGenerating = false;
        SetActivityIndicator(cancelled ? System::UnicodeString(L"Cancelled")
                                       : System::UnicodeString(L"Ready"),
                             false);
        UpdateContextMeter();
        UpdateStatusBar();
        UpdateControlStates();
    };

    SetActivityIndicator(L"Starting autonomous agent...", true);
    UpdateStatusBar();
    UpdateControlStates();
    FAgent->StartTask(FSettings, contextBeforePrompt, AAgentPrompt, agentCb);
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::StartSingleFileFix(
    const TCompilerDiagnostic& ADiag,
    const System::UnicodeString& AFilePath,
    int AFocusLine,
    const System::UnicodeString& AUserTitle)
{
    if (!FLLMClient)
    {
        return;
    }

    System::UnicodeString fileText;
    bool fromOpenBuffer = false;
    if (!TEditorHelper::ReadFileOrBuffer(AFilePath, fileText, fromOpenBuffer))
    {
        AppendLog(L"[Fix] Could not read target file: " + AFilePath);
        return;
    }

    int startLine = 1;
    int endLine = 1;
    int totalLines = 0;
    System::UnicodeString rawSlice;
    const System::UnicodeString numberedWindow = TEditorHelper::ExtractLineWindowWithBounds(
        fileText, AFocusLine, 30, 30, startLine, endLine, totalLines, &rawSlice);

    const System::UnicodeString fileName = System::Sysutils::ExtractFileName(AFilePath);
    System::UnicodeString displayBody;
    if (!ADiag.Message.IsEmpty())
    {
        displayBody =
            TCompilerErrorFixer::FormatDiagnosticLine(ADiag) +
            L"\r\n\r\n[Context lines " + System::Sysutils::IntToStr(startLine) +
            L".." + System::Sysutils::IntToStr(endLine) + L" of " +
            System::Sysutils::IntToStr(totalLines) + L"]\r\n" + numberedWindow;
    }
    else
    {
        displayBody =
            L"Analyze code around " + fileName + L":" + System::Sysutils::IntToStr(AFocusLine) +
            L"\r\n\r\n[Context lines " + System::Sysutils::IntToStr(startLine) +
            L".." + System::Sysutils::IntToStr(endLine) + L" of " +
            System::Sysutils::IntToStr(totalLines) + L"]\r\n" + numberedWindow;
    }

    AppendMessage(AUserTitle, displayBody, static_cast<System::Uitypes::TColor>(0x00D48A3B));

    const System::UnicodeString fixPrompt =
        TCompilerErrorFixer::BuildSingleFileFixPrompt(
            ADiag, AFilePath, AFocusLine, startLine, endLine, numberedWindow);

    TLLMRequest req;
    req.ServerUrl = FSettings.ServerUrl;
    req.ModelName = FSettings.ModelName;
    req.ApiKey = FSettings.ApiKey;
    req.TimeoutMs = FSettings.TimeoutMs;
    req.Temperature = 0.1;
    req.Stream = true;
    req.ReasoningEffort = FSettings.ReasoningEffort;

    const System::UnicodeString fileExt =
        System::Sysutils::LowerCase(System::Sysutils::ExtractFileExt(AFilePath));
    const bool isDelphiFile =
        (fileExt == L".pas" || fileExt == L".dpr" || fileExt == L".dpk" ||
         fileExt == L".inc" || fileExt == L".lpr");
    const System::UnicodeString fenceLang = isDelphiFile ? L"pascal" : L"cpp";

    TLLMMessage sysMsg;
    sysMsg.Role = L"system";
    sysMsg.Content =
        (isDelphiFile
            ? System::UnicodeString(L"You are an expert Delphi 13.2 (RAD Studio Win64/Win32) compiler diagnostic fixer. ")
            : System::UnicodeString(L"You are an expert C++Builder 13.2 (Clang Win64) compiler diagnostic fixer. ")) +
        L"Inspect the compiler diagnostic and the exact line slice provided. "
        L"Briefly explain the root cause in 1-2 sentences, then output ONE fenced ```" + fenceLang + L"``` code block "
        L"containing ONLY the complete corrected replacement for lines " +
        System::Sysutils::IntToStr(startLine) + L".." + System::Sysutils::IntToStr(endLine) +
        L" (without line numbers or '|' prefixes, preserving unchanged lines inside that range).";
    req.Messages.push_back(sysMsg);

    TLLMMessage userMsg;
    userMsg.Role = L"user";
    userMsg.Content = fixPrompt;
    req.Messages.push_back(userMsg);

    FIsGenerating = true;
    FAssistantHeaderPrinted = false;
    FReasoningHeaderPrinted = false;
    FInsideThinkTag = false;
    FStreamTagCarry = L"";
    FActiveAssistantBuffer = L"";
    FActiveReasoningBuffer = L"";
    FCurrentChatReasoningChars = 0;
    FLastChatReasoningTick = 0;
    FHasPendingCodeFix = false;
    HidePendingEditConfirmation();
    FCurrentAssistantReply = L"";
    SetActivityIndicator(L"Analyzing error in " + fileName + L"...", true);
    UpdateStatusBar();
    UpdateControlStates();

    TPendingCodeFix fixDraft;
    fixDraft.FilePath = AFilePath;
    fixDraft.StartLine = startLine;
    fixDraft.EndLine = endLine;
    fixDraft.OriginalFragment = rawSlice;
    fixDraft.DiagnosticSummary = ADiag.Message.IsEmpty()
        ? (fileName + L":" + System::Sysutils::IntToStr(AFocusLine))
        : TCompilerErrorFixer::FormatDiagnosticLine(ADiag);

    TLLMCallbacks callbacks;
    callbacks.OnTextDelta = [this](const System::UnicodeString& delta) {
        FCurrentAssistantReply += delta;
        AppendStreamDelta(delta, L"Fix");
    };

    callbacks.OnReasoningDelta = [this](const System::UnicodeString& deltaReasoning) {
        AppendReasoningDelta(deltaReasoning, L"Fix");
    };

    callbacks.OnError = [this](const System::UnicodeString& errText) {
        AppendMessage(L"LLM Error", errText, static_cast<System::Uitypes::TColor>(0x003333D6));
    };

    callbacks.OnCompleted = [this, fixDraft](const TLLMResponse& resp) {
        if (!resp.Cancelled && resp.Success)
        {
            if (FActiveAssistantBuffer.IsEmpty() && !resp.Content.IsEmpty())
            {
                AppendStreamDelta(resp.Content, L"Fix");
            }
            if (FActiveReasoningBuffer.IsEmpty() && !resp.ReasoningContent.IsEmpty())
            {
                AppendReasoningDelta(resp.ReasoningContent, L"Fix");
            }
            FinishStreamBlock();

            System::UnicodeString fixedFragment;
            if (TCompilerErrorFixer::TryExtractCodeFixFromReply(resp.Content, fixedFragment))
            {
                TPendingCodeFix appliedFix = fixDraft;
                appliedFix.NewFragment = fixedFragment;
                FPendingCodeFix = appliedFix;
                FHasPendingCodeFix = true;

                const System::UnicodeString title =
                    L"Proposed Fix Diff (" + System::Sysutils::ExtractFileName(appliedFix.FilePath) +
                    L":" + System::Sysutils::IntToStr(appliedFix.StartLine) + L".." +
                    System::Sysutils::IntToStr(appliedFix.EndLine) + L")";
                const System::UnicodeString diffText = TEditorHelper::BuildLineDiff(
                    appliedFix.OriginalFragment,
                    appliedFix.NewFragment,
                    appliedFix.StartLine,
                    120);
                AppendDiffMessage(title, diffText);

                if (FSettings.AutoApproveEdits && !FSettings.ReadOnlyMode &&
                    !TEditorHelper::IsDfmFilePath(appliedFix.FilePath))
                {
                    System::UnicodeString applyErr;
                    if (TEditorHelper::ReplaceLineRange(
                            appliedFix.FilePath,
                            appliedFix.StartLine,
                            appliedFix.EndLine,
                            appliedFix.NewFragment,
                            applyErr))
                    {
                        AppendLog(
                            L"[Fix] Auto-approved and applied fix to " +
                            System::Sysutils::ExtractFileName(appliedFix.FilePath) +
                            L" lines " + System::Sysutils::IntToStr(appliedFix.StartLine) +
                            L".." + System::Sysutils::IntToStr(appliedFix.EndLine) +
                            L" (Ctrl+Z supported).");
                        if (FErrorFixer)
                        {
                            FErrorFixer->MarkFileEdited(appliedFix.FilePath);
                        }
                        FHasPendingCodeFix = false;
                        FIsGenerating = false;
                        SetActivityIndicator(L"Auto-applied fix (Ctrl+Z to undo)", false);
                    }
                    else
                    {
                        AppendLog(L"[Fix error] " + applyErr);
                        FHasPendingCodeFix = false;
                        FIsGenerating = false;
                        SetActivityIndicator(L"Ready", false);
                    }
                    UpdateStatusBar();
                    UpdateControlStates();
                    return;
                }

                ShowPendingCodeFixConfirmation(FPendingCodeFix);
                FIsGenerating = false;
                SetActivityIndicator(
                    FSettings.ReadOnlyMode
                        ? System::UnicodeString(L"Read-Only: Apply disabled")
                        : System::UnicodeString(L"Waiting for Apply Edit / Reject"),
                    false);
                UpdateStatusBar();
                UpdateControlStates();
                return;
            }

            AppendLog(L"[Fix] Model did not return a fenced code block to apply.");
        }
        else if (resp.Cancelled)
        {
            FinishStreamBlock();
            AppendLog(L"[Fix] Cancelled by user.");
        }
        else
        {
            FinishStreamBlock();
        }

        FIsGenerating = false;
        SetActivityIndicator(resp.Cancelled ? System::UnicodeString(L"Cancelled")
                                            : System::UnicodeString(L"Ready"),
                             false);
        UpdateStatusBar();
        UpdateControlStates();
    };

    FActiveCancelToken = FLLMClient->SendChatCompletionAsync(req, callbacks, FAliveFlag);
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::SendPrompt()
{
    if (FIsGenerating || (FAgent && FAgent->IsRunning()) || FHasPendingCodeFix ||
        FPromptMemo == nullptr || !FLLMClient)
    {
        return;
    }

    const System::UnicodeString rawPrompt = FPromptMemo->Text.Trim();
    if (rawPrompt.IsEmpty())
    {
        return;
    }

    if (FSettings.ServerUrl.Trim().IsEmpty() || FSettings.ModelName.Trim().IsEmpty())
    {
        AppendLog(L"Please configure Server URL and Model Name in Settings first.");
        return;
    }

    const TAgentMode mode = GetCurrentMode();
    FPromptMemo->Clear();

    const System::UnicodeString expandedPrompt = ExpandPromptShortcuts(rawPrompt);

    if (mode == TAgentMode::Agent && FAgent)
    {
        StartAutonomousPrompt(L"You (Agent)", rawPrompt, expandedPrompt, false);
        return;
    }

    // Режим Chat (обычный потоковый диалог)
    AppendMessage(L"You (Chat)", rawPrompt, static_cast<System::Uitypes::TColor>(0x00D48A3B));

    TLLMMessage userMsg;
    userMsg.Role = L"user";
    userMsg.Content = expandedPrompt;
    FConversationHistory.push_back(userMsg);

    const int limit = (FSettings.ContextLimitTokens > 0) ? FSettings.ContextLimitTokens : 32768;
    if (FSettings.AutoCompactHistory &&
        EstimateChatPromptTokens(FConversationHistory) > (limit * 3) / 4)
    {
        CompactConversationHistory(true);
    }
    UpdateContextMeter();

    TLLMRequest req;
    req.ServerUrl = FSettings.ServerUrl;
    req.ModelName = FSettings.ModelName;
    req.ApiKey = FSettings.ApiKey;
    req.TimeoutMs = FSettings.TimeoutMs;
    req.Temperature = 0.2;
    req.Stream = true;
    req.ReasoningEffort = FSettings.ReasoningEffort;

    if (!FSettings.SystemPrompt.Trim().IsEmpty())
    {
        TLLMMessage sysMsg;
        sysMsg.Role = L"system";
        sysMsg.Content = FSettings.SystemPrompt;
        req.Messages.push_back(sysMsg);
    }

    for (const TLLMMessage& msg : FConversationHistory)
    {
        req.Messages.push_back(msg);
    }

    FIsGenerating = true;
    FAssistantHeaderPrinted = false;
    FReasoningHeaderPrinted = false;
    FInsideThinkTag = false;
    FStreamTagCarry = L"";
    FActiveAssistantBuffer = L"";
    FActiveReasoningBuffer = L"";
    FCurrentChatReasoningChars = 0;
    FLastChatReasoningTick = 0;
    FCurrentAssistantReply = L"";
    SetActivityIndicator(L"Chat · Waiting for LLM...", true);
    UpdateStatusBar();
    UpdateControlStates();

    TLLMCallbacks callbacks;
    callbacks.OnTextDelta = [this](const System::UnicodeString& delta) {
        FCurrentAssistantReply += delta;
        AppendStreamDelta(delta, L"Chat");
    };

    callbacks.OnReasoningDelta = [this](const System::UnicodeString& deltaReasoning) {
        AppendReasoningDelta(deltaReasoning, L"Chat");
    };

    callbacks.OnError = [this](const System::UnicodeString& errText) {
        AppendMessage(L"LLM Error", errText, static_cast<System::Uitypes::TColor>(0x003333D6));
    };

    callbacks.OnCompleted = [this](const TLLMResponse& resp) {
        if (!resp.Cancelled && resp.Success)
        {
            if (FActiveAssistantBuffer.IsEmpty() && !resp.Content.IsEmpty())
            {
                AppendStreamDelta(resp.Content, L"Chat");
            }
            if (FActiveReasoningBuffer.IsEmpty() && !resp.ReasoningContent.IsEmpty())
            {
                AppendReasoningDelta(resp.ReasoningContent, L"Chat");
            }
            const System::UnicodeString cleanAssistantText =
                !FActiveAssistantBuffer.Trim().IsEmpty()
                    ? FActiveAssistantBuffer.Trim()
                    : resp.Content;
            FinishStreamBlock();

            if (!cleanAssistantText.IsEmpty())
            {
                TLLMMessage assistantMsg;
                assistantMsg.Role = L"assistant";
                assistantMsg.Content = cleanAssistantText;
                FConversationHistory.push_back(assistantMsg);
            }
        }
        else if (resp.Cancelled)
        {
            FinishStreamBlock();
            AppendLog(L"Generation cancelled by user.");
        }
        else
        {
            FinishStreamBlock();
        }

        FIsGenerating = false;
        SetActivityIndicator(resp.Cancelled ? System::UnicodeString(L"Cancelled")
                                            : System::UnicodeString(L"Ready"),
                             false);
        UpdateContextMeter();
        UpdateStatusBar();
        UpdateControlStates();
    };

    FActiveCancelToken = FLLMClient->SendChatCompletionAsync(req, callbacks, FAliveFlag);
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::FixBuildErrors()
{
    if (FIsGenerating || (FAgent && FAgent->IsRunning()) || FHasPendingCodeFix)
    {
        return;
    }

    if (FSettings.ServerUrl.Trim().IsEmpty() || FSettings.ModelName.Trim().IsEmpty())
    {
        AppendLog(L"Please configure Server URL and Model Name in Settings first.");
        return;
    }

    if (!FErrorFixer || !FErrorFixer->HasDiagnostics())
    {
        AppendLog(L"[Fix] No compiler errors or warnings captured from the last build.");
        return;
    }

    TCompilerDiagnostic primaryDiag;
    if (!FErrorFixer->GetPrimaryDiagnostic(primaryDiag))
    {
        return;
    }

    const std::vector<TCompilerDiagnostic> allDiags = FErrorFixer->GetDiagnostics();
    const bool useAgent =
        TCompilerErrorFixer::RequiresAutonomousAgent(primaryDiag, allDiags) ||
        primaryDiag.FilePath.Trim().IsEmpty() ||
        primaryDiag.Line <= 0;

    if (useAgent && FAgent)
    {
        const System::UnicodeString diagSummary = FErrorFixer->FormatDiagnosticsSummary(20);
        System::UnicodeString contextSection;
        if (!primaryDiag.FilePath.Trim().IsEmpty())
        {
            System::UnicodeString fileText;
            bool fromOpenBuffer = false;
            if (TEditorHelper::ReadFileOrBuffer(primaryDiag.FilePath, fileText, fromOpenBuffer))
            {
                int startLine = 1;
                int endLine = 1;
                int totalLines = 0;
                const int targetLine = (primaryDiag.Line > 0) ? primaryDiag.Line : 1;
                const System::UnicodeString snippet = TEditorHelper::ExtractLineWindowWithBounds(
                    fileText, targetLine, 30, 30, startLine, endLine, totalLines);
                contextSection =
                    L"\r\n\r\nContext around " + primaryDiag.FilePath +
                    L":" + System::Sysutils::IntToStr(targetLine) +
                    L" (lines " + System::Sysutils::IntToStr(startLine) +
                    L".." + System::Sysutils::IntToStr(endLine) + L"):\r\n" + snippet;
            }
        }

        const System::UnicodeString agentPrompt =
            L"Fix the following C++Builder/Delphi Win64 compiler/linker diagnostics from the last build. "
            L"Inspect related units/headers if cross-file symbols or includes/uses are involved, propose minimal edits via patch_file/edit_file, "
            L"and verify the build using compile_project.\r\n\r\n" +
            diagSummary + contextSection;

        StartAutonomousPrompt(
            L"Fix Build Errors (Agent)",
            diagSummary,
            agentPrompt,
            true);
        return;
    }

    StartSingleFileFix(
        primaryDiag,
        primaryDiag.FilePath,
        primaryDiag.Line,
        L"Fix Build Error (" + System::Sysutils::ExtractFileName(primaryDiag.FilePath) +
            L":" + System::Sysutils::IntToStr(primaryDiag.Line) + L")");
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::FixErrorAtCursor()
{
    if (FIsGenerating || (FAgent && FAgent->IsRunning()) || FHasPendingCodeFix)
    {
        AppendLog(L"[Fix] Another AI operation is already in progress.");
        return;
    }

    if (FSettings.ServerUrl.Trim().IsEmpty() || FSettings.ModelName.Trim().IsEmpty())
    {
        AppendLog(L"Please configure Server URL and Model Name in Settings first.");
        return;
    }

    const TEditorContext ctx = TEditorHelper::CaptureActiveContext(30, 30);
    if (!ctx.IsValid || ctx.FilePath.Trim().IsEmpty())
    {
        AppendLog(L"[Fix] No active C++ code editor view.");
        return;
    }

    TCompilerDiagnostic matchedDiag;
    bool foundDiag = false;
    if (FErrorFixer)
    {
        foundDiag = FErrorFixer->FindDiagnosticNearCursor(ctx.FilePath, ctx.CursorLine, matchedDiag);
    }

    const std::vector<TCompilerDiagnostic> singleList =
        foundDiag ? std::vector<TCompilerDiagnostic>{matchedDiag}
                  : std::vector<TCompilerDiagnostic>{};

    const bool isHeader = TCompilerErrorFixer::IsHeaderFilePath(ctx.FilePath);
    const bool needsAgent =
        foundDiag && TCompilerErrorFixer::RequiresAutonomousAgent(matchedDiag, singleList);

    if ((needsAgent || (isHeader && foundDiag)) && FAgent)
    {
        const System::UnicodeString diagLine =
            TCompilerErrorFixer::FormatDiagnosticLine(matchedDiag);
        const System::UnicodeString agentPrompt =
            L"Fix the compiler error/warning at cursor in " + ctx.FilePath +
            L":" + System::Sysutils::IntToStr(ctx.CursorLine) +
            L". Because this involves a header file or include/linker issue, inspect related project files and fix it safely.\r\n\r\n"
            L"Diagnostic: " + diagLine + L"\r\n\r\n"
            L"Context around cursor (±30 lines):\r\n" + ctx.SurroundingSnippet;

        StartAutonomousPrompt(
            L"AI Fix at Cursor (Agent)",
            diagLine,
            agentPrompt,
            true);
        return;
    }

    if (!foundDiag)
    {
        matchedDiag.Severity = TDiagnosticSeverity::Warning;
        matchedDiag.Tool = L"editor";
        matchedDiag.FilePath = ctx.FilePath;
        matchedDiag.Line = ctx.CursorLine;
        matchedDiag.Column = ctx.CursorColumn;
        matchedDiag.Message =
            L"No cached compiler diagnostic on line " + System::Sysutils::IntToStr(ctx.CursorLine) +
            L"; inspect this code region for compiler errors, warnings, or bugs and fix it.";
    }

    const System::UnicodeString title =
        L"AI Fix at Cursor (" + System::Sysutils::ExtractFileName(ctx.FilePath) +
        L":" + System::Sysutils::IntToStr(ctx.CursorLine) + L")";

    StartSingleFileFix(matchedDiag, ctx.FilePath, ctx.CursorLine, title);
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::CancelGeneration()
{
    if (FHasPendingCodeFix)
    {
        FHasPendingCodeFix = false;
        HidePendingEditConfirmation();
        AppendLog(L"[Fix] Pending code fix cancelled.");
        SetActivityIndicator(L"Cancelled", false);
        UpdateStatusBar();
        UpdateControlStates();
        return;
    }

    if (!FIsGenerating && !(FAgent && FAgent->IsRunning()))
    {
        return;
    }

    HidePendingEditConfirmation();
    SetActivityIndicator(L"Cancelling...", true);
    if (FAgent && FAgent->IsRunning())
    {
        FAgent->Cancel();
        AppendLog(L"Cancelling autonomous agent...");
        return;
    }

    FActiveCancelToken.Cancel();
    if (FLLMClient)
    {
        FLLMClient->CancelActive();
    }
    AppendLog(L"Cancelling active request...");
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnApproveEditClick(System::TObject* /*Sender*/)
{
    if (FSettings.ReadOnlyMode)
    {
        AppendLog(L"[Read-Only] Apply Edit blocked because Read-Only Mode is enabled.");
        return;
    }

    HidePendingEditConfirmation();

    if (FHasPendingCodeFix)
    {
        const TPendingCodeFix fix = FPendingCodeFix;
        FHasPendingCodeFix = false;

        System::UnicodeString errText;
        if (TEditorHelper::ReplaceLineRange(
                fix.FilePath, fix.StartLine, fix.EndLine, fix.NewFragment, errText))
        {
            AppendLog(
                L"[Fix] Applied fix to " + System::Sysutils::ExtractFileName(fix.FilePath) +
                L" lines " + System::Sysutils::IntToStr(fix.StartLine) + L".." +
                System::Sysutils::IntToStr(fix.EndLine) +
                L" (Undo supported via Ctrl+Z).");
            if (FErrorFixer)
            {
                FErrorFixer->MarkFileEdited(fix.FilePath);
            }
            SetActivityIndicator(L"Fix applied (Ctrl+Z to undo)", false);
        }
        else
        {
            AppendLog(L"[Fix error] " + errText);
            SetActivityIndicator(L"Ready", false);
        }

        UpdateStatusBar();
        UpdateControlStates();
        return;
    }

    if (FAgent)
    {
        FAgent->ConfirmPendingEdit(true);
    }
    UpdateStatusBar();
    UpdateControlStates();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnRejectEditClick(System::TObject* /*Sender*/)
{
    HidePendingEditConfirmation();

    if (FHasPendingCodeFix)
    {
        FHasPendingCodeFix = false;
        AppendLog(
            L"[Fix] User rejected proposed fix to " +
            System::Sysutils::ExtractFileName(FPendingCodeFix.FilePath) + L".");
        SetActivityIndicator(L"Fix rejected", false);
        UpdateStatusBar();
        UpdateControlStates();
        return;
    }

    if (FAgent)
    {
        FAgent->ConfirmPendingEdit(false);
    }
    UpdateStatusBar();
    UpdateControlStates();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnModeChange(System::TObject* /*Sender*/)
{
    if (FUpdatingOptionControls)
    {
        return;
    }
    FSettings.DefaultMode = GetCurrentMode();
    TAgentSettingsStore::Save(FSettings);
    UpdateStatusBar();
    AppendLog(
        System::UnicodeString(L"Switched mode to: ") +
        ((FSettings.DefaultMode == TAgentMode::Agent) ? L"Agent" : L"Chat"));
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnProfileChange(System::TObject* /*Sender*/)
{
    if (FUpdatingOptionControls || FProfileCombo == nullptr)
    {
        return;
    }

    const int profileIdx = (FProfileCombo->ItemIndex == 1) ? 1 : 0;
    FSettings.SelectProfile(profileIdx);
    TAgentSettingsStore::Save(FSettings);
    UpdateStatusBar();
    UpdateContextMeter();
    AppendLog(
        L"Switched LLM profile to: " + FSettings.GetActiveProfile().Name +
        L" (" + FSettings.ModelName + L" @ " + FSettings.ServerUrl + L")");
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnShowThinkingClick(System::TObject* /*Sender*/)
{
    if (FUpdatingOptionControls || FShowThinkingCheck == nullptr)
    {
        return;
    }

    FSettings.ShowThinking = FShowThinkingCheck->Checked;
    TAgentSettingsStore::Save(FSettings);
    RebuildChatTranscript();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnReadOnlyClick(System::TObject* /*Sender*/)
{
    if (FUpdatingOptionControls || FReadOnlyCheck == nullptr)
    {
        return;
    }

    FSettings.ReadOnlyMode = FReadOnlyCheck->Checked;
    TAgentSettingsStore::Save(FSettings);
    UpdateStatusBar();
    UpdateControlStates();
    AppendLog(
        FSettings.ReadOnlyMode
            ? L"Read-Only Mode enabled: all file writes blocked."
            : L"Read-Only Mode disabled: file edits allowed.");
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnAutoApproveClick(System::TObject* /*Sender*/)
{
    if (FUpdatingOptionControls || FAutoApproveCheck == nullptr)
    {
        return;
    }

    FSettings.AutoApproveEdits = FAutoApproveCheck->Checked;
    TAgentSettingsStore::Save(FSettings);
    UpdateStatusBar();
    UpdateControlStates();
    AppendLog(
        FSettings.AutoApproveEdits
            ? L"Auto-Approve enabled: non-.dfm edits will apply automatically (with colored Diff log & Ctrl+Z)."
            : L"Auto-Approve disabled: manual Apply Edit confirmation required.");
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnCompactClick(System::TObject* /*Sender*/)
{
    if (FIsGenerating || (FAgent && FAgent->IsRunning()) || FHasPendingCodeFix)
    {
        return;
    }
    CompactConversationHistory(false);
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnSendClick(System::TObject* /*Sender*/)
{
    SendPrompt();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnStopClick(System::TObject* /*Sender*/)
{
    CancelGeneration();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnFixErrorsClick(System::TObject* /*Sender*/)
{
    FixBuildErrors();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnClearClick(System::TObject* /*Sender*/)
{
    if (FIsGenerating || (FAgent && FAgent->IsRunning()) || FHasPendingCodeFix)
    {
        return;
    }
    if (FChatHistory != nullptr)
    {
        FChatHistory->Clear();
    }
    FConversationHistory.clear();
    FTranscriptEntries.clear();
    FLastKnownAgentTokens = -1;
    UpdateContextMeter();
    UpdateControlStates();
    AppendLog(L"Conversation history cleared.");
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnSettingsClick(System::TObject* /*Sender*/)
{
    std::unique_ptr<TAgentSettingsDialog> dlg(new TAgentSettingsDialog(nullptr, FSettings));
    if (dlg->ShowModal() == mrOk)
    {
        FSettings = dlg->GetEditedSettings(FSettings);
        TAgentSettingsStore::Save(FSettings);
        SyncOptionControlsFromSettings();
        RebuildChatTranscript();
        UpdateStatusBar();
        UpdateContextMeter();
        UpdateControlStates();
        AppendLog(
            L"Settings saved (" + FSettings.GetActiveProfile().Name +
            L": " + FSettings.ModelName + L") -> " +
            TAgentSettingsStore::GetSettingsFilePath());
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnHelpClick(System::TObject* /*Sender*/)
{
    std::unique_ptr<Vcl::Forms::TForm> helpForm(
        new Vcl::Forms::TForm(static_cast<System::Classes::TComponent*>(nullptr), 0));
    helpForm->Caption = L"CppAgentPlugin — Краткая справка и архитектура";
    helpForm->BorderStyle = Vcl::Forms::TFormBorderStyle::bsSizeable;
    helpForm->Position = Vcl::Forms::TPosition::poScreenCenter;
    helpForm->ClientWidth = 680;
    helpForm->ClientHeight = 560;

    Vcl::Extctrls::TPanel* bottomBar = new Vcl::Extctrls::TPanel(helpForm.get());
    bottomBar->Parent = helpForm.get();
    bottomBar->Align = Vcl::Controls::TAlign::alBottom;
    bottomBar->Height = 44;
    bottomBar->BevelOuter = Vcl::Controls::bvNone;
    bottomBar->Padding->SetBounds(10, 6, 10, 8);
    bottomBar->Visible = true;

    Vcl::Stdctrls::TButton* closeBtn = new Vcl::Stdctrls::TButton(bottomBar);
    closeBtn->Parent = bottomBar;
    closeBtn->Align = Vcl::Controls::TAlign::alRight;
    closeBtn->Width = 100;
    closeBtn->Caption = L"Закрыть";
    closeBtn->ModalResult = mrOk;
    closeBtn->Default = true;
    closeBtn->Cancel = true;
    closeBtn->Visible = true;

    Vcl::Stdctrls::TMemo* helpMemo = new Vcl::Stdctrls::TMemo(helpForm.get());
    helpMemo->Parent = helpForm.get();
    helpMemo->Align = Vcl::Controls::TAlign::alClient;
    helpMemo->AlignWithMargins = true;
    helpMemo->Margins->SetBounds(10, 10, 10, 2);
    helpMemo->ReadOnly = true;
    helpMemo->ScrollBars = System::Uitypes::TScrollStyle::ssVertical;
    helpMemo->WordWrap = true;
    helpMemo->Font->Name = L"Consolas";
    helpMemo->Font->Size = 9;
    helpMemo->Visible = true;

    if (Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAIDEThemingServices themeServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAIDEThemingServices),
                reinterpret_cast<void**>(&themeServices)) == S_OK &&
            themeServices)
        {
            themeServices->ApplyTheme(helpForm.get());
            if (Vcl::Themes::TCustomStyleServices* style = themeServices->GetIDEStyleServices())
            {
                helpMemo->Color = style->GetSystemColor(Vcl::Graphics::clWindow);
                helpMemo->Font->Color = style->GetSystemColor(Vcl::Graphics::clWindowText);
            }
        }
    }

    helpMemo->Text =
        L"CppAgentPlugin — локальный AI-агент для RAD Studio 13.2 (C++Builder & Delphi, Win64 IDE)\r\n"
        L"===================================================================================\r\n\r\n"
        L"1. ПАНЕЛЬ ИНСТРУМЕНТОВ И ЭЛЕМЕНТЫ УПРАВЛЕНИЯ (ЧТО ЗА ЧТО ОТВЕЧАЕТ)\r\n"
        L"-----------------------------------------------------------------------------------\r\n"
        L"  [Chat / Agent]   : Режим работы. Chat — обычный диалог со стримингом;\r\n"
        L"                     Agent — автономный агент с вызовом инструментов IDE и сборкой.\r\n"
        L"  [Fast / Deep]    : Быстрое переключение профилей LLM (например, локальная быстрая\r\n"
        L"                     модель 300 с vs Strata Qwen4 35B reasoning_effort=high, 600 с).\r\n"
        L"  [Clear]          : Очистить историю переписки и сбросить текущий контекст.\r\n"
        L"  [Settings]       : URL API, модель, Reasoning Effort, таймаут, Test & Refresh\r\n"
        L"                     (/health + /v1/models), System Prompt, Enable Web Access, Token.\r\n"
        L"  [?]              : Открыть эту справку.\r\n"
        L"  [Show thinking]  : Показывать или скрывать блоки размышлений <think> / reasoning.\r\n"
        L"  [Read-Only]      : Безопасный режим инспекции (запрещает edit_file / patch_file / Apply).\r\n"
        L"  [Auto-Approve]   : Автоматически применять правки без ручного нажатия Apply Edit\r\n"
        L"                     (цветной Diff и откат Ctrl+Z сохраняются; .dfm/.fmx защищены).\r\n"
        L"  [Ctx: Xk/Yk]     : Заполнение контекста. Нажмите для ручного сжатия (Compaction).\r\n"
        L"  [Fix Build]      : Автоматический разбор и исправление ошибок компилятора (bcc64/dcc64).\r\n"
        L"  [Send / Stop]    : Отправить запрос (Ctrl+Enter) или прервать генерацию/запрос.\r\n"
        L"  [Apply / Reject] : Подтвердить или отклонить предложенный патч после просмотра Diff.\r\n\r\n"
        L"2. ГОРЯЧИЕ КЛАВИШИ И ШОРТКАТЫ В ЗАПРОСЕ\r\n"
        L"-----------------------------------------------------------------------------------\r\n"
        L"  Ctrl+Enter       : Отправить сообщение из поля ввода.\r\n"
        L"  Alt+I            : Встроенная (inline) генерация/правка прямо в редакторе кода\r\n"
        L"                     вокруг курсора или выделения (с превью Diff и откатом Ctrl+Z).\r\n"
        L"  @file            : Вставить в запрос содержимое активного файла в редакторе.\r\n"
        L"  @selection       : Вставить выделенный фрагмент кода (или окно вокруг курсора).\r\n"
        L"  ПКМ в редакторе  : Пункт 'AI: Fix Error at Cursor' — исправление ошибки под курсором.\r\n"
        L"  Ctrl+Z           : Штатный откат любой правки плагина (через IOTAEditWriter).\r\n\r\n"
        L"3. ИНСТРУМЕНТЫ АВТОНОМНОГО АГЕНТА (C++, DELPHI И МИГРАЦИЯ DELPHI -> C++)\r\n"
        L"-----------------------------------------------------------------------------------\r\n"
        L"  get_project_files   : Список файлов проекта (.cpp/.h/.hpp, .pas/.dpr/.dpk/.inc,\r\n"
        L"                        read-only .dfm/.fmx) и тип проекта (cppbuilder / delphi).\r\n"
        L"  search_in_files     : Grep-поиск по проекту и несохранённым буферам (file:line).\r\n"
        L"  read_file           : Чтение файлов (UTF-8 / Windows-1251 ANSI) и форм .dfm/.fmx\r\n"
        L"                        через ObjectBinaryToText (строго read-only).\r\n"
        L"  list_external_dir   : Просмотр папок вне проекта (старые проекты Delphi, SDK).\r\n"
        L"  search_external_dir : Grep-поиск по внешней папке (удобно при переносе Delphi -> C++).\r\n"
        L"  patch_file          : Точечная замена диапазона строк (предпочтительный способ).\r\n"
        L"  edit_file           : Полная замена небольших файлов (<120 строк).\r\n"
        L"  compile_project     : Асинхронная сборка через MSBuild и сбор диагностики.\r\n"
        L"  github_browse       : Обзор и чтение файлов GitHub-репозиториев (при Web Access ON).\r\n"
        L"  fetch_url           : Чтение документации/страниц с очисткой HTML (лимит 16000 симв.).\r\n"
        L"  search_web          : Поиск в интернете (DuckDuckGo HTML, при Web Access ON).\r\n\r\n"
        L"4. АРХИТЕКТУРА МОДУЛЕЙ (ЧТО ЗА ЧТО ОТВЕЧАЕТ В ИСХОДНИКАХ)\r\n"
        L"-----------------------------------------------------------------------------------\r\n"
        L"  CppAgentReg.*       : Регистрация Design-Time пакета и эксперта в RAD Studio IDE.\r\n"
        L"  CppAgentWizard.*    : Меню Tools -> C++ AI Agent, горячая клавиша Alt+I и диалог.\r\n"
        L"  AgentDockableForm.* : Док-окно INTACustomDockableForm и привязка TAgentChatPanel.\r\n"
        L"  AgentChatPanel.*    : Весь UI чата, стриминг, Diff, профили, контекст и справка.\r\n"
        L"  AgentSettings.*     : Настройки (INI), профили Fast/Deep, /health и /v1/models.\r\n"
        L"  AgentLLMClient.*    : Асинхронный SSE-клиент (TTask::Run + TThread::Queue), Strata.\r\n"
        L"  AutonomousAgent.*   : Цикл агента (Tool Calling / XML), валидация и Diff-подтверждение.\r\n"
        L"  EditorHelper.*      : IOTAEditReader/Writer (Ctrl+Z), UTF-8/ANSI и чтение .dfm/.fmx.\r\n"
        L"  CompilerErrorFixer.*: IOTACompileNotifier, парсинг bcc64/ilink64/dcc64 и Fix Build.\r\n"
        L"  WebToolHelper.*     : github_browse, fetch_url (SSRF-защита), search_web, external dir.\r\n\r\n"
        L"5. О ПРОЕКТЕ\r\n"
        L"-----------------------------------------------------------------------------------\r\n"
        L"  Плагин полностью написан на C++17 (Win64 bcc64) в Google AI Studio\r\n"
        L"  (https://aistudio.google.com/) с помощью модели Gemini (models/gemini-4-hydrogen).";

    helpMemo->SelStart = 0;
    helpMemo->SelLength = 0;
    helpForm->ActiveControl = closeBtn;
    helpForm->ShowModal();
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnPromptKeyDown(
    System::TObject* /*Sender*/,
    System::Word& Key,
    System::Classes::TShiftState Shift)
{
    if (Key == VK_RETURN && Shift.Contains(System::Classes::ssCtrl))
    {
        Key = 0;
        SendPrompt();
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentChatPanel::OnPromptKeyPress(
    System::TObject* /*Sender*/,
    System::WideChar& Key)
{
    // Подавляем символ перевода строки (LF = 10), который приходит после Ctrl+Enter
    if (Key == L'\n' && (GetKeyState(VK_CONTROL) & 0x8000) != 0)
    {
        Key = 0;
    }
}
//---------------------------------------------------------------------------

Designintf::TEditState __fastcall TAgentChatPanel::GetHostEditState() const
{
    Designintf::TEditState state;
    if (FPromptMemo != nullptr && FPromptMemo->Focused())
    {
        if (FPromptMemo->SelLength > 0)
        {
            state << Designintf::TEditStates::esCanCopy
                  << Designintf::TEditStates::esCanCut
                  << Designintf::TEditStates::esCanDelete;
        }
        state << Designintf::TEditStates::esCanPaste
              << Designintf::TEditStates::esCanSelectAll;
        if (FPromptMemo->CanUndo)
        {
            state << Designintf::TEditStates::esCanUndo;
        }
    }
    else if (FChatHistory != nullptr && FChatHistory->Focused())
    {
        if (FChatHistory->SelLength > 0)
        {
            state << Designintf::TEditStates::esCanCopy;
        }
        state << Designintf::TEditStates::esCanSelectAll;
    }
    return state;
}
//---------------------------------------------------------------------------

bool __fastcall TAgentChatPanel::ExecuteHostEditAction(Designintf::TEditAction Action)
{
    Vcl::Stdctrls::TCustomEdit* activeEdit = nullptr;
    bool isReadOnly = true;

    if (FPromptMemo != nullptr && FPromptMemo->Focused())
    {
        activeEdit = FPromptMemo;
        isReadOnly = false;
    }
    else if (FChatHistory != nullptr && FChatHistory->Focused())
    {
        activeEdit = FChatHistory;
        isReadOnly = true;
    }

    if (activeEdit == nullptr)
    {
        return false;
    }

    switch (Action)
    {
        case Designintf::TEditAction::eaCopy:
            activeEdit->CopyToClipboard();
            return true;
        case Designintf::TEditAction::eaCut:
            if (!isReadOnly) activeEdit->CutToClipboard();
            return true;
        case Designintf::TEditAction::eaPaste:
            if (!isReadOnly) activeEdit->PasteFromClipboard();
            return true;
        case Designintf::TEditAction::eaDelete:
            if (!isReadOnly) activeEdit->ClearSelection();
            return true;
        case Designintf::TEditAction::eaSelectAll:
            activeEdit->SelectAll();
            return true;
        case Designintf::TEditAction::eaUndo:
            if (!isReadOnly) activeEdit->Undo();
            return true;
        default:
            return false;
    }
}
//---------------------------------------------------------------------------
