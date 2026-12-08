//---------------------------------------------------------------------------
#pragma hdrstop

#include "AgentSettings.h"
#include "AgentLLMClient.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#include <ToolsAPI.hpp>
#pragma clang diagnostic pop
#include <System.IniFiles.hpp>
#include <System.IOUtils.hpp>
#include <System.SysUtils.hpp>
#include <algorithm>
#include <memory>
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

namespace
{
    int __fastcall ClampProfileIndex(int AIndex)
    {
        return (AIndex == 1) ? 1 : 0;
    }

    System::UnicodeString __fastcall NormalizeReasoningEffort(const System::UnicodeString& AVal)
    {
        const System::UnicodeString lower = System::Sysutils::LowerCase(AVal.Trim());
        if (lower == L"none" || lower == L"low" || lower == L"medium" ||
            lower == L"high" || lower == L"auto")
        {
            return lower;
        }
        return L"auto";
    }
}
//---------------------------------------------------------------------------

TLLMProfile::TLLMProfile()
    : TimeoutMs(300000)
    , ReasoningEffort(L"auto")
    , ContextLimitTokens(32768)
{
}
//---------------------------------------------------------------------------

TAgentSettings::TAgentSettings()
    : ActiveProfileIndex(0)
    , TimeoutMs(300000)
    , ReasoningEffort(L"none")
    , ContextLimitTokens(32768)
    , SystemPrompt(
          L"You are an expert RAD Studio 13.2 (C++Builder Win64 Clang and Delphi VCL/FMX/OTA) engineer. "
          L"Provide clean, compile-ready modern C++ code by default, or Object Pascal when editing a Delphi project, "
          L"and assist with migrating legacy Delphi units/forms into C++Builder.")
    , DefaultMode(TAgentMode::Chat)
    , ReadOnlyMode(false)
    , AutoApproveEdits(false)
    , ShowThinking(false)
    , AutoCompactHistory(true)
    , EnableWebTools(false)
    , GitHubToken(L"")
{
    Profiles[0].Name = L"Fast";
    Profiles[0].ServerUrl = L"http://127.0.0.1:1234/v1/chat/completions";
    Profiles[0].ModelName = L"qwen3.5-9b-super-coder";
    Profiles[0].ApiKey = L"";
    Profiles[0].TimeoutMs = 300000;
    Profiles[0].ReasoningEffort = L"none";
    Profiles[0].ContextLimitTokens = 32768;

    Profiles[1].Name = L"Deep";
    Profiles[1].ServerUrl = L"http://127.0.0.1:8080/v1/chat/completions";
    Profiles[1].ModelName = L"Qwen4-35B-A3B-Compact.strata";
    Profiles[1].ApiKey = L"";
    Profiles[1].TimeoutMs = 600000;
    Profiles[1].ReasoningEffort = L"high";
    Profiles[1].ContextLimitTokens = 65536;

    SelectProfile(0);
}
//---------------------------------------------------------------------------

void __fastcall TAgentSettings::SelectProfile(int AIndex)
{
    ActiveProfileIndex = ClampProfileIndex(AIndex);
    const TLLMProfile& p = Profiles[ActiveProfileIndex];
    ServerUrl = p.ServerUrl;
    ModelName = p.ModelName;
    ApiKey = p.ApiKey;
    TimeoutMs = p.TimeoutMs;
    ReasoningEffort = p.ReasoningEffort;
    ContextLimitTokens = p.ContextLimitTokens;
}
//---------------------------------------------------------------------------

void __fastcall TAgentSettings::CommitActiveToProfile()
{
    TLLMProfile& p = Profiles[ClampProfileIndex(ActiveProfileIndex)];
    p.ServerUrl = ServerUrl;
    p.ModelName = ModelName;
    p.ApiKey = ApiKey;
    p.TimeoutMs = TimeoutMs;
    p.ReasoningEffort = ReasoningEffort;
    p.ContextLimitTokens = ContextLimitTokens;
}
//---------------------------------------------------------------------------

const TLLMProfile& __fastcall TAgentSettings::GetActiveProfile() const
{
    return Profiles[ClampProfileIndex(ActiveProfileIndex)];
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TAgentSettingsStore::GetSettingsFilePath()
{
    System::UnicodeString baseDir;

    if (Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAServices100 otaServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAServices100),
                reinterpret_cast<void**>(&otaServices)) == S_OK &&
            otaServices)
        {
            baseDir = otaServices->GetApplicationDataDirectory();
        }
    }

    if (baseDir.IsEmpty())
    {
        baseDir = System::Ioutils::TPath::GetHomePath();
    }

    const System::UnicodeString pluginDir =
        System::Ioutils::TPath::Combine(baseDir, L"CppAgentPlugin");
    System::Sysutils::ForceDirectories(pluginDir);

    return System::Ioutils::TPath::Combine(pluginDir, L"settings.ini");
}
//---------------------------------------------------------------------------

TAgentSettings __fastcall TAgentSettingsStore::Load()
{
    TAgentSettings settings;
    const System::UnicodeString path = GetSettingsFilePath();
    if (!System::Sysutils::FileExists(path))
    {
        return settings;
    }

    std::unique_ptr<System::Inifiles::TMemIniFile> ini(
        new System::Inifiles::TMemIniFile(path, System::Sysutils::TEncoding::UTF8));

    // Миграция/совместимость со старой секцией [LLM] -> Profile0
    const System::UnicodeString legacyUrl =
        ini->ReadString(L"LLM", L"ServerUrl", settings.Profiles[0].ServerUrl);
    const System::UnicodeString legacyModel =
        ini->ReadString(L"LLM", L"ModelName", settings.Profiles[0].ModelName);
    const System::UnicodeString legacyKey =
        ini->ReadString(L"LLM", L"ApiKey", settings.Profiles[0].ApiKey);
    const int legacyTimeout =
        ini->ReadInteger(L"LLM", L"TimeoutMs", settings.Profiles[0].TimeoutMs);

    settings.Profiles[0].Name = ini->ReadString(L"Profile0", L"Name", settings.Profiles[0].Name);
    settings.Profiles[0].ServerUrl = ini->ReadString(L"Profile0", L"ServerUrl", legacyUrl);
    settings.Profiles[0].ModelName = ini->ReadString(L"Profile0", L"ModelName", legacyModel);
    settings.Profiles[0].ApiKey = ini->ReadString(L"Profile0", L"ApiKey", legacyKey);
    settings.Profiles[0].TimeoutMs = std::max(5000, ini->ReadInteger(L"Profile0", L"TimeoutMs", legacyTimeout));
    settings.Profiles[0].ReasoningEffort = NormalizeReasoningEffort(
        ini->ReadString(L"Profile0", L"ReasoningEffort", settings.Profiles[0].ReasoningEffort));
    settings.Profiles[0].ContextLimitTokens = std::max(
        4096, ini->ReadInteger(L"Profile0", L"ContextLimitTokens", settings.Profiles[0].ContextLimitTokens));

    settings.Profiles[1].Name = ini->ReadString(L"Profile1", L"Name", settings.Profiles[1].Name);
    settings.Profiles[1].ServerUrl = ini->ReadString(L"Profile1", L"ServerUrl", settings.Profiles[1].ServerUrl);
    settings.Profiles[1].ModelName = ini->ReadString(L"Profile1", L"ModelName", settings.Profiles[1].ModelName);
    settings.Profiles[1].ApiKey = ini->ReadString(L"Profile1", L"ApiKey", settings.Profiles[1].ApiKey);
    settings.Profiles[1].TimeoutMs = std::max(5000, ini->ReadInteger(L"Profile1", L"TimeoutMs", settings.Profiles[1].TimeoutMs));
    settings.Profiles[1].ReasoningEffort = NormalizeReasoningEffort(
        ini->ReadString(L"Profile1", L"ReasoningEffort", settings.Profiles[1].ReasoningEffort));
    settings.Profiles[1].ContextLimitTokens = std::max(
        4096, ini->ReadInteger(L"Profile1", L"ContextLimitTokens", settings.Profiles[1].ContextLimitTokens));

    const System::UnicodeString encodedPrompt = ini->ReadString(L"LLM", L"SystemPrompt", L"");
    if (!encodedPrompt.IsEmpty())
    {
        settings.SystemPrompt = System::Sysutils::StringReplace(
            encodedPrompt, L"\\n", L"\r\n",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
    }

    const int modeVal = ini->ReadInteger(L"UI", L"DefaultMode", 0);
    settings.DefaultMode = (modeVal == 1) ? TAgentMode::Agent : TAgentMode::Chat;
    settings.ReadOnlyMode = ini->ReadBool(L"UI", L"ReadOnlyMode", false);
    settings.AutoApproveEdits = ini->ReadBool(L"UI", L"AutoApproveEdits", false);
    settings.ShowThinking = ini->ReadBool(L"UI", L"ShowThinking", false);
    settings.AutoCompactHistory = ini->ReadBool(L"UI", L"AutoCompactHistory", true);
    settings.EnableWebTools = ini->ReadBool(L"UI", L"EnableWebTools", false);
    settings.GitHubToken = ini->ReadString(L"Web", L"GitHubToken", L"");

    const int activeProfile = ini->ReadInteger(L"UI", L"ActiveProfile", 0);
    settings.SelectProfile(activeProfile);

    return settings;
}
//---------------------------------------------------------------------------

void __fastcall TAgentSettingsStore::Save(const TAgentSettings& ASettings)
{
    TAgentSettings copy = ASettings;
    copy.CommitActiveToProfile();

    const System::UnicodeString path = GetSettingsFilePath();
    std::unique_ptr<System::Inifiles::TMemIniFile> ini(
        new System::Inifiles::TMemIniFile(path, System::Sysutils::TEncoding::UTF8));

    for (int i = 0; i < 2; ++i)
    {
        const System::UnicodeString sec = L"Profile" + System::Sysutils::IntToStr(i);
        const TLLMProfile& p = copy.Profiles[i];
        ini->WriteString(sec, L"Name", p.Name.Trim());
        ini->WriteString(sec, L"ServerUrl", p.ServerUrl.Trim());
        ini->WriteString(sec, L"ModelName", p.ModelName.Trim());
        ini->WriteString(sec, L"ApiKey", p.ApiKey.Trim());
        ini->WriteInteger(sec, L"TimeoutMs", std::max(5000, p.TimeoutMs));
        ini->WriteString(sec, L"ReasoningEffort", NormalizeReasoningEffort(p.ReasoningEffort));
        ini->WriteInteger(sec, L"ContextLimitTokens", std::max(4096, p.ContextLimitTokens));
    }

    ini->WriteString(L"LLM", L"ServerUrl", copy.ServerUrl.Trim());
    ini->WriteString(L"LLM", L"ModelName", copy.ModelName.Trim());
    ini->WriteString(L"LLM", L"ApiKey", copy.ApiKey.Trim());
    ini->WriteInteger(L"LLM", L"TimeoutMs", std::max(5000, copy.TimeoutMs));

    System::UnicodeString encodedPrompt = System::Sysutils::StringReplace(
        copy.SystemPrompt, L"\r\n", L"\\n",
        System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
    encodedPrompt = System::Sysutils::StringReplace(
        encodedPrompt, L"\n", L"\\n",
        System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
    ini->WriteString(L"LLM", L"SystemPrompt", encodedPrompt);

    ini->WriteInteger(L"UI", L"DefaultMode",
        (copy.DefaultMode == TAgentMode::Agent) ? 1 : 0);
    ini->WriteInteger(L"UI", L"ActiveProfile", ClampProfileIndex(copy.ActiveProfileIndex));
    ini->WriteBool(L"UI", L"ReadOnlyMode", copy.ReadOnlyMode);
    ini->WriteBool(L"UI", L"AutoApproveEdits", copy.AutoApproveEdits);
    ini->WriteBool(L"UI", L"ShowThinking", copy.ShowThinking);
    ini->WriteBool(L"UI", L"AutoCompactHistory", copy.AutoCompactHistory);
    ini->WriteBool(L"UI", L"EnableWebTools", copy.EnableWebTools);
    ini->WriteString(L"Web", L"GitHubToken", copy.GitHubToken.Trim());
    ini->UpdateFile();
}
//---------------------------------------------------------------------------

// Используем конструктор TForm(AOwner, 0) (CreateNew), чтобы избежать поиска .dfm ресурса
__fastcall TAgentSettingsDialog::TAgentSettingsDialog(
    System::Classes::TComponent* AOwner,
    const TAgentSettings& ASettings)
    : Vcl::Forms::TForm(AOwner, 0)
    , FProfileCombo(nullptr)
    , FUrlEdit(nullptr)
    , FTestButton(nullptr)
    , FProbeStatusLabel(nullptr)
    , FModelCombo(nullptr)
    , FReasoningCombo(nullptr)
    , FTimeoutEdit(nullptr)
    , FContextLimitEdit(nullptr)
    , FApiKeyEdit(nullptr)
    , FReadOnlyCheck(nullptr)
    , FAutoApproveCheck(nullptr)
    , FShowThinkingCheck(nullptr)
    , FAutoCompactCheck(nullptr)
    , FWebToolsCheck(nullptr)
    , FGitHubTokenEdit(nullptr)
    , FSystemPromptMemo(nullptr)
    , FOkButton(nullptr)
    , FCancelButton(nullptr)
    , FWorkingSettings(ASettings)
    , FDialogProfileIndex(ClampProfileIndex(ASettings.ActiveProfileIndex))
    , FIsProbing(false)
    , FAliveFlag(std::make_shared<std::atomic<bool>>(true))
{
    FWorkingSettings.CommitActiveToProfile();
    BuildLayout(FWorkingSettings);
}
//---------------------------------------------------------------------------

__fastcall TAgentSettingsDialog::~TAgentSettingsDialog()
{
    if (FAliveFlag)
    {
        FAliveFlag->store(false);
    }
    if (FProbeCancelFlag)
    {
        FProbeCancelFlag->store(true);
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentSettingsDialog::BuildLayout(const TAgentSettings& ASettings)
{
    Caption = L"C++ AI Agent — Settings (Stage 8)";
    BorderStyle = Vcl::Forms::TFormBorderStyle::bsDialog;
    Position = Vcl::Forms::TPosition::poScreenCenter;
    ClientWidth = 560;
    ClientHeight = 590;

    auto makeLabel = [this](const System::UnicodeString& ACaption, int ALeft, int ATop) {
        Vcl::Stdctrls::TLabel* lbl = new Vcl::Stdctrls::TLabel(this);
        lbl->Parent = this;
        lbl->Left = ALeft;
        lbl->Top = ATop;
        lbl->Caption = ACaption;
        return lbl;
    };

    makeLabel(L"Active Profile (switches URL, Model, Reasoning & Timeout):", 16, 12);
    FProfileCombo = new Vcl::Stdctrls::TComboBox(this);
    FProfileCombo->Parent = this;
    FProfileCombo->Left = 16;
    FProfileCombo->Top = 32;
    FProfileCombo->Width = 240;
    FProfileCombo->Style = Vcl::Stdctrls::TComboBoxStyle::csDropDownList;
    FProfileCombo->Items->Add(L"Fast (4B / 9B Quick Edits)");
    FProfileCombo->Items->Add(L"Deep (Strata 35B / Qwen3.8)");
    FProfileCombo->ItemIndex = FDialogProfileIndex;
    FProfileCombo->OnChange = OnProfileChange;

    FTestButton = new Vcl::Stdctrls::TButton(this);
    FTestButton->Parent = this;
    FTestButton->Left = 266;
    FTestButton->Top = 30;
    FTestButton->Width = 128;
    FTestButton->Height = 26;
    FTestButton->Caption = L"Test & Refresh";
    FTestButton->Hint = L"Check GET /health and refresh models from GET /v1/models";
    FTestButton->ShowHint = true;
    FTestButton->OnClick = OnTestClick;

    FProbeStatusLabel = makeLabel(L"Test /health & /v1/models", 402, 35);
    FProbeStatusLabel->AutoSize = false;
    FProbeStatusLabel->Width = 142;
    FProbeStatusLabel->Height = 18;
    FProbeStatusLabel->ShowHint = true;
    FProbeStatusLabel->Hint = FProbeStatusLabel->Caption;

    makeLabel(L"Server URL (OpenAI Chat Completions, e.g. http://127.0.0.1:8080/v1/chat/completions):", 16, 66);
    FUrlEdit = new Vcl::Stdctrls::TEdit(this);
    FUrlEdit->Parent = this;
    FUrlEdit->Left = 16;
    FUrlEdit->Top = 86;
    FUrlEdit->Width = 528;

    makeLabel(L"Model Name (editable or select from /v1/models):", 16, 118);
    FModelCombo = new Vcl::Stdctrls::TComboBox(this);
    FModelCombo->Parent = this;
    FModelCombo->Left = 16;
    FModelCombo->Top = 138;
    FModelCombo->Width = 376;
    FModelCombo->Style = Vcl::Stdctrls::TComboBoxStyle::csDropDown;

    makeLabel(L"Timeout (ms):", 406, 118);
    FTimeoutEdit = new Vcl::Stdctrls::TEdit(this);
    FTimeoutEdit->Parent = this;
    FTimeoutEdit->Left = 406;
    FTimeoutEdit->Top = 138;
    FTimeoutEdit->Width = 138;

    makeLabel(L"Reasoning Effort (Strata):", 16, 172);
    FReasoningCombo = new Vcl::Stdctrls::TComboBox(this);
    FReasoningCombo->Parent = this;
    FReasoningCombo->Left = 16;
    FReasoningCombo->Top = 192;
    FReasoningCombo->Width = 176;
    FReasoningCombo->Style = Vcl::Stdctrls::TComboBoxStyle::csDropDownList;
    FReasoningCombo->Items->Add(L"auto (omit)");
    FReasoningCombo->Items->Add(L"none");
    FReasoningCombo->Items->Add(L"low");
    FReasoningCombo->Items->Add(L"medium");
    FReasoningCombo->Items->Add(L"high");

    makeLabel(L"Context Limit (tokens):", 206, 172);
    FContextLimitEdit = new Vcl::Stdctrls::TEdit(this);
    FContextLimitEdit->Parent = this;
    FContextLimitEdit->Left = 206;
    FContextLimitEdit->Top = 192;
    FContextLimitEdit->Width = 128;

    makeLabel(L"API Key (optional):", 348, 172);
    FApiKeyEdit = new Vcl::Stdctrls::TEdit(this);
    FApiKeyEdit->Parent = this;
    FApiKeyEdit->Left = 348;
    FApiKeyEdit->Top = 192;
    FApiKeyEdit->Width = 196;
    FApiKeyEdit->PasswordChar = L'*';

    FReadOnlyCheck = new Vcl::Stdctrls::TCheckBox(this);
    FReadOnlyCheck->Parent = this;
    FReadOnlyCheck->Left = 16;
    FReadOnlyCheck->Top = 230;
    FReadOnlyCheck->Width = 148;
    FReadOnlyCheck->Caption = L"Read-Only Mode";
    FReadOnlyCheck->Checked = ASettings.ReadOnlyMode;

    FShowThinkingCheck = new Vcl::Stdctrls::TCheckBox(this);
    FShowThinkingCheck->Parent = this;
    FShowThinkingCheck->Left = 174;
    FShowThinkingCheck->Top = 230;
    FShowThinkingCheck->Width = 148;
    FShowThinkingCheck->Caption = L"Show thinking";
    FShowThinkingCheck->Checked = ASettings.ShowThinking;

    FAutoCompactCheck = new Vcl::Stdctrls::TCheckBox(this);
    FAutoCompactCheck->Parent = this;
    FAutoCompactCheck->Left = 332;
    FAutoCompactCheck->Top = 230;
    FAutoCompactCheck->Width = 212;
    FAutoCompactCheck->Caption = L"Auto-compact context (>75%)";
    FAutoCompactCheck->Checked = ASettings.AutoCompactHistory;

    FAutoApproveCheck = new Vcl::Stdctrls::TCheckBox(this);
    FAutoApproveCheck->Parent = this;
    FAutoApproveCheck->Left = 16;
    FAutoApproveCheck->Top = 256;
    FAutoApproveCheck->Width = 310;
    FAutoApproveCheck->Caption = L"Auto-Approve edits (skip Apply prompt, .dfm stays RO)";
    FAutoApproveCheck->Checked = ASettings.AutoApproveEdits;

    FWebToolsCheck = new Vcl::Stdctrls::TCheckBox(this);
    FWebToolsCheck->Parent = this;
    FWebToolsCheck->Left = 16;
    FWebToolsCheck->Top = 282;
    FWebToolsCheck->Width = 320;
    FWebToolsCheck->Caption = L"Enable Web Access (fetch_url, github_browse, search_web)";
    FWebToolsCheck->Checked = ASettings.EnableWebTools;

    makeLabel(L"GitHub Token (optional):", 348, 266);
    FGitHubTokenEdit = new Vcl::Stdctrls::TEdit(this);
    FGitHubTokenEdit->Parent = this;
    FGitHubTokenEdit->Left = 348;
    FGitHubTokenEdit->Top = 284;
    FGitHubTokenEdit->Width = 196;
    FGitHubTokenEdit->PasswordChar = L'*';
    FGitHubTokenEdit->Text = ASettings.GitHubToken;

    makeLabel(L"Global System Prompt (shared across Fast & Deep profiles):", 16, 320);
    FSystemPromptMemo = new Vcl::Stdctrls::TMemo(this);
    FSystemPromptMemo->Parent = this;
    FSystemPromptMemo->Left = 16;
    FSystemPromptMemo->Top = 340;
    FSystemPromptMemo->Width = 528;
    FSystemPromptMemo->Height = 186;
    FSystemPromptMemo->ScrollBars = System::Uitypes::TScrollStyle::ssVertical;
    FSystemPromptMemo->WordWrap = true;
    FSystemPromptMemo->Text = ASettings.SystemPrompt;

    FOkButton = new Vcl::Stdctrls::TButton(this);
    FOkButton->Parent = this;
    FOkButton->Caption = L"Save";
    FOkButton->Default = true;
    FOkButton->Left = 364;
    FOkButton->Top = 542;
    FOkButton->Width = 86;
    FOkButton->Height = 32;
    FOkButton->OnClick = OnOkClick;

    FCancelButton = new Vcl::Stdctrls::TButton(this);
    FCancelButton->Parent = this;
    FCancelButton->Caption = L"Cancel";
    FCancelButton->Cancel = true;
    FCancelButton->ModalResult = mrCancel;
    FCancelButton->Left = 458;
    FCancelButton->Top = 542;
    FCancelButton->Width = 86;
    FCancelButton->Height = 32;

    LoadProfileIntoControls(FDialogProfileIndex);

    if (Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAIDEThemingServices themeServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAIDEThemingServices),
                reinterpret_cast<void**>(&themeServices)) == S_OK &&
            themeServices)
        {
            themeServices->ApplyTheme(this);
        }
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentSettingsDialog::LoadProfileIntoControls(int AProfileIndex)
{
    const TLLMProfile& p = FWorkingSettings.Profiles[ClampProfileIndex(AProfileIndex)];

    if (FUrlEdit != nullptr) FUrlEdit->Text = p.ServerUrl;
    if (FModelCombo != nullptr) FModelCombo->Text = p.ModelName;
    if (FApiKeyEdit != nullptr) FApiKeyEdit->Text = p.ApiKey;
    if (FTimeoutEdit != nullptr) FTimeoutEdit->Text = System::Sysutils::IntToStr(p.TimeoutMs);
    if (FContextLimitEdit != nullptr) FContextLimitEdit->Text = System::Sysutils::IntToStr(p.ContextLimitTokens);

    if (FReasoningCombo != nullptr)
    {
        const System::UnicodeString eff = NormalizeReasoningEffort(p.ReasoningEffort);
        if (eff == L"none") FReasoningCombo->ItemIndex = 1;
        else if (eff == L"low") FReasoningCombo->ItemIndex = 2;
        else if (eff == L"medium") FReasoningCombo->ItemIndex = 3;
        else if (eff == L"high") FReasoningCombo->ItemIndex = 4;
        else FReasoningCombo->ItemIndex = 0;
    }
}
//---------------------------------------------------------------------------

bool __fastcall TAgentSettingsDialog::SaveControlsIntoProfile(int AProfileIndex, bool AShowErrorFocus)
{
    int parsedTimeout = 0;
    if (FTimeoutEdit == nullptr ||
        !System::Sysutils::TryStrToInt(FTimeoutEdit->Text.Trim(), parsedTimeout) ||
        parsedTimeout < 1000)
    {
        if (AShowErrorFocus && FTimeoutEdit != nullptr && FTimeoutEdit->CanFocus())
        {
            FTimeoutEdit->SetFocus();
        }
        return false;
    }

    int parsedContext = 0;
    if (FContextLimitEdit == nullptr ||
        !System::Sysutils::TryStrToInt(FContextLimitEdit->Text.Trim(), parsedContext) ||
        parsedContext < 2048)
    {
        if (AShowErrorFocus && FContextLimitEdit != nullptr && FContextLimitEdit->CanFocus())
        {
            FContextLimitEdit->SetFocus();
        }
        return false;
    }

    TLLMProfile& p = FWorkingSettings.Profiles[ClampProfileIndex(AProfileIndex)];
    if (FUrlEdit != nullptr) p.ServerUrl = FUrlEdit->Text.Trim();
    if (FModelCombo != nullptr) p.ModelName = FModelCombo->Text.Trim();
    if (FApiKeyEdit != nullptr) p.ApiKey = FApiKeyEdit->Text.Trim();
    p.TimeoutMs = parsedTimeout;
    p.ContextLimitTokens = parsedContext;

    if (FReasoningCombo != nullptr)
    {
        switch (FReasoningCombo->ItemIndex)
        {
            case 1: p.ReasoningEffort = L"none"; break;
            case 2: p.ReasoningEffort = L"low"; break;
            case 3: p.ReasoningEffort = L"medium"; break;
            case 4: p.ReasoningEffort = L"high"; break;
            default: p.ReasoningEffort = L"auto"; break;
        }
    }

    return true;
}
//---------------------------------------------------------------------------

void __fastcall TAgentSettingsDialog::OnProfileChange(System::TObject* /*Sender*/)
{
    if (FProfileCombo == nullptr)
    {
        return;
    }

    SaveControlsIntoProfile(FDialogProfileIndex, false);
    FDialogProfileIndex = ClampProfileIndex(FProfileCombo->ItemIndex);
    LoadProfileIntoControls(FDialogProfileIndex);
    if (FProbeStatusLabel != nullptr)
    {
        FProbeStatusLabel->Caption = L"Profile switched.";
        FProbeStatusLabel->Hint = FProbeStatusLabel->Caption;
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentSettingsDialog::OnTestClick(System::TObject* /*Sender*/)
{
    if (FUrlEdit == nullptr || FIsProbing)
    {
        return;
    }

    const System::UnicodeString url = FUrlEdit->Text.Trim();
    if (url.IsEmpty())
    {
        if (FProbeStatusLabel != nullptr)
        {
            FProbeStatusLabel->Caption = L"Enter Server URL first.";
        }
        return;
    }

    if (FProbeCancelFlag)
    {
        FProbeCancelFlag->store(true);
    }
    FProbeCancelFlag = std::make_shared<std::atomic<bool>>(false);
    FIsProbing = true;
    if (FTestButton != nullptr) FTestButton->Enabled = false;
    if (FProbeStatusLabel != nullptr)
    {
        FProbeStatusLabel->Caption = L"Checking /health & /v1/models...";
        FProbeStatusLabel->Hint = FProbeStatusLabel->Caption;
    }

    const System::UnicodeString apiKey = (FApiKeyEdit != nullptr) ? FApiKeyEdit->Text.Trim() : L"";
    TAgentLLMClient::ProbeServerAsync(
        url,
        apiKey,
        FProbeCancelFlag,
        FAliveFlag,
        [this](const TServerProbeResult& res) {
            FIsProbing = false;
            if (FTestButton != nullptr) FTestButton->Enabled = true;

            if (!res.Models.empty() && FModelCombo != nullptr)
            {
                const System::UnicodeString currentModel = FModelCombo->Text.Trim();
                FModelCombo->Items->BeginUpdate();
                FModelCombo->Items->Clear();
                for (const System::UnicodeString& m : res.Models)
                {
                    FModelCombo->Items->Add(m);
                }
                FModelCombo->Items->EndUpdate();

                if (!currentModel.IsEmpty())
                {
                    FModelCombo->Text = currentModel;
                }
                else
                {
                    FModelCombo->ItemIndex = 0;
                    FModelCombo->Text = res.Models[0];
                }
            }

            if (FProbeStatusLabel != nullptr)
            {
                FProbeStatusLabel->Caption = res.SummaryText;
                FProbeStatusLabel->Hint = res.DetailText;
            }
        });
}
//---------------------------------------------------------------------------

void __fastcall TAgentSettingsDialog::OnOkClick(System::TObject* /*Sender*/)
{
    if (!SaveControlsIntoProfile(FDialogProfileIndex, true))
    {
        return;
    }

    ModalResult = mrOk;
}
//---------------------------------------------------------------------------

TAgentSettings __fastcall TAgentSettingsDialog::GetEditedSettings(const TAgentSettings& ABase) const
{
    TAgentSettings result = FWorkingSettings;
    result.DefaultMode = ABase.DefaultMode;
    result.SelectProfile(FDialogProfileIndex);

    if (FSystemPromptMemo != nullptr) result.SystemPrompt = FSystemPromptMemo->Text;
    if (FReadOnlyCheck != nullptr) result.ReadOnlyMode = FReadOnlyCheck->Checked;
    if (FAutoApproveCheck != nullptr) result.AutoApproveEdits = FAutoApproveCheck->Checked;
    if (FShowThinkingCheck != nullptr) result.ShowThinking = FShowThinkingCheck->Checked;
    if (FAutoCompactCheck != nullptr) result.AutoCompactHistory = FAutoCompactCheck->Checked;
    if (FWebToolsCheck != nullptr) result.EnableWebTools = FWebToolsCheck->Checked;
    if (FGitHubTokenEdit != nullptr) result.GitHubToken = FGitHubTokenEdit->Text.Trim();

    return result;
}
//---------------------------------------------------------------------------
