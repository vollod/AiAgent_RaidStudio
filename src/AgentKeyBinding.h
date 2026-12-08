//---------------------------------------------------------------------------
#ifndef AgentKeyBindingH
#define AgentKeyBindingH
//---------------------------------------------------------------------------
#include <System.Classes.hpp>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#include <ToolsAPI.hpp>
#pragma clang diagnostic pop
#include <Vcl.Forms.hpp>
#include <Vcl.StdCtrls.hpp>
#include <Vcl.Controls.hpp>
#include <atomic>
#include <functional>
#include <memory>
#include "EditorHelper.h"
#include "AgentLLMClient.h"
//---------------------------------------------------------------------------

class TInlinePromptDialog : public Vcl::Forms::TForm
{
private:
    TEditorContext FContext;
    Vcl::Stdctrls::TLabel* FHeaderLabel;
    Vcl::Stdctrls::TLabel* FStatusLabel;
    Vcl::Stdctrls::TMemo* FPromptMemo;
    Vcl::Stdctrls::TMemo* FOutputMemo;
    Vcl::Stdctrls::TMemo* FContextPreviewMemo;
    Vcl::Stdctrls::TButton* FAskAiButton;
    Vcl::Stdctrls::TButton* FStopButton;
    Vcl::Stdctrls::TButton* FApplyButton;
    Vcl::Stdctrls::TButton* FSendToChatButton;
    Vcl::Stdctrls::TButton* FCancelButton;

    bool FSendToChatRequested;
    bool FIsGenerating;
    std::unique_ptr<TAgentLLMClient> FLLMClient;
    std::shared_ptr<std::atomic<bool>> FAliveFlag;
    TLLMCancelToken FActiveCancelToken;

    void __fastcall BuildLayout();
    void __fastcall UpdateControlStates();
    void __fastcall StartAiGeneration();
    void __fastcall StopAiGeneration();
    void __fastcall OnAskAiClick(System::TObject* Sender);
    void __fastcall OnStopClick(System::TObject* Sender);
    void __fastcall OnApplyClick(System::TObject* Sender);
    void __fastcall OnSendToChatClick(System::TObject* Sender);
    void __fastcall OnPromptKeyDown(System::TObject* Sender, System::Word& Key,
                                    System::Classes::TShiftState Shift);

public:
    __fastcall TInlinePromptDialog(System::Classes::TComponent* AOwner, const TEditorContext& AContext);
    __fastcall virtual ~TInlinePromptDialog() override;

    System::UnicodeString __fastcall GetPromptOrCodeText() const;
    System::UnicodeString __fastcall GetInstructionText() const;
    bool __fastcall IsSendToChatRequested() const;
};

class TAgentKeyBinding : public Toolsapi::TNotifierObject, public Toolsapi::IOTAKeyboardBinding
{
public:
    using TSendToChatCallback = std::function<void(const TEditorContext&, const System::UnicodeString&)>;

private:
    TSendToChatCallback FSendToChatCallback;

    void __fastcall OnInlineCodeKeyProc(const Toolsapi::_di_IOTAKeyContext Context,
                                         System::Classes::TShortCut KeyCode,
                                         Toolsapi::TKeyBindingResult& BindingResult);
    void __fastcall LogBindingMessage(const System::UnicodeString& AText);

public:
    __fastcall TAgentKeyBinding(TSendToChatCallback ASendToChatCallback = nullptr);
    __fastcall virtual ~TAgentKeyBinding();

    // System::IInterface
    virtual HRESULT __stdcall QueryInterface(const GUID& IID, void** Obj) override;
    virtual ULONG __stdcall AddRef() override;
    virtual ULONG __stdcall Release() override;

    // Toolsapi::IOTANotifier
    virtual void __fastcall AfterSave() override;
    virtual void __fastcall BeforeSave() override;
    virtual void __fastcall Destroyed() override;
    virtual void __fastcall Modified() override;

    // Toolsapi::IOTAKeyboardBinding
    virtual Toolsapi::TBindingType __fastcall GetBindingType() override;
    virtual System::UnicodeString __fastcall GetDisplayName() override;
    virtual System::UnicodeString __fastcall GetName() override;
    virtual void __fastcall BindKeyboard(const Toolsapi::_di_IOTAKeyBindingServices BindingServices) override;
};

//---------------------------------------------------------------------------
#endif
