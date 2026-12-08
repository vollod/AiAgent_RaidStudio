//---------------------------------------------------------------------------
#ifndef AgentSettingsH
#define AgentSettingsH
//---------------------------------------------------------------------------
#include <System.Classes.hpp>
#include <Vcl.Forms.hpp>
#include <Vcl.StdCtrls.hpp>
#include <Vcl.Controls.hpp>
#include <atomic>
#include <memory>
//---------------------------------------------------------------------------

enum class TAgentMode : unsigned char
{
    Chat = 0,
    Agent = 1
};

struct TLLMProfile
{
    System::UnicodeString Name;
    System::UnicodeString ServerUrl;
    System::UnicodeString ModelName;
    System::UnicodeString ApiKey;
    int TimeoutMs;
    System::UnicodeString ReasoningEffort;
    int ContextLimitTokens;

    TLLMProfile();
};

struct TAgentSettings
{
    TLLMProfile Profiles[2];
    int ActiveProfileIndex;

    // Зеркальные поля активного профиля для совместимости со всеми модулями
    System::UnicodeString ServerUrl;
    System::UnicodeString ModelName;
    System::UnicodeString ApiKey;
    int TimeoutMs;
    System::UnicodeString ReasoningEffort;
    int ContextLimitTokens;

    // Глобальные настройки (общие для всех моделей и профилей)
    System::UnicodeString SystemPrompt;
    TAgentMode DefaultMode;
    bool ReadOnlyMode;
    bool AutoApproveEdits;
    bool ShowThinking;
    bool AutoCompactHistory;
    bool EnableWebTools;
    System::UnicodeString GitHubToken;

    TAgentSettings();

    void __fastcall SelectProfile(int AIndex);
    void __fastcall CommitActiveToProfile();
    const TLLMProfile& __fastcall GetActiveProfile() const;
};

class TAgentSettingsStore
{
public:
    static System::UnicodeString __fastcall GetSettingsFilePath();
    static TAgentSettings __fastcall Load();
    static void __fastcall Save(const TAgentSettings& ASettings);
};

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winconsistent-missing-override"
class TAgentSettingsDialog : public Vcl::Forms::TForm
{
private:
    Vcl::Stdctrls::TComboBox* FProfileCombo;
    Vcl::Stdctrls::TEdit* FUrlEdit;
    Vcl::Stdctrls::TButton* FTestButton;
    Vcl::Stdctrls::TLabel* FProbeStatusLabel;
    Vcl::Stdctrls::TComboBox* FModelCombo;
    Vcl::Stdctrls::TComboBox* FReasoningCombo;
    Vcl::Stdctrls::TEdit* FTimeoutEdit;
    Vcl::Stdctrls::TEdit* FContextLimitEdit;
    Vcl::Stdctrls::TEdit* FApiKeyEdit;
    Vcl::Stdctrls::TCheckBox* FReadOnlyCheck;
    Vcl::Stdctrls::TCheckBox* FAutoApproveCheck;
    Vcl::Stdctrls::TCheckBox* FShowThinkingCheck;
    Vcl::Stdctrls::TCheckBox* FAutoCompactCheck;
    Vcl::Stdctrls::TCheckBox* FWebToolsCheck;
    Vcl::Stdctrls::TEdit* FGitHubTokenEdit;
    Vcl::Stdctrls::TMemo* FSystemPromptMemo;
    Vcl::Stdctrls::TButton* FOkButton;
    Vcl::Stdctrls::TButton* FCancelButton;

    TAgentSettings FWorkingSettings;
    int FDialogProfileIndex;
    bool FIsProbing;
    std::shared_ptr<std::atomic<bool>> FAliveFlag;
    std::shared_ptr<std::atomic<bool>> FProbeCancelFlag;

    void __fastcall BuildLayout(const TAgentSettings& ASettings);
    void __fastcall LoadProfileIntoControls(int AProfileIndex);
    bool __fastcall SaveControlsIntoProfile(int AProfileIndex, bool AShowErrorFocus);
    void __fastcall OnProfileChange(System::TObject* Sender);
    void __fastcall OnTestClick(System::TObject* Sender);
    void __fastcall OnOkClick(System::TObject* Sender);

public:
    __fastcall TAgentSettingsDialog(System::Classes::TComponent* AOwner, const TAgentSettings& ASettings);
    __fastcall virtual ~TAgentSettingsDialog() override;

    TAgentSettings __fastcall GetEditedSettings(const TAgentSettings& ABase) const;
};
#pragma clang diagnostic pop

//---------------------------------------------------------------------------
#endif
