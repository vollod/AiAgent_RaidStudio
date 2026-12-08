//---------------------------------------------------------------------------
#ifndef CppAgentWizardH
#define CppAgentWizardH
//---------------------------------------------------------------------------
#include <System.Classes.hpp>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#include <ToolsAPI.hpp>
#pragma clang diagnostic pop
#include <Vcl.ActnList.hpp>
#include <Vcl.ExtCtrls.hpp>
#include <Vcl.Menus.hpp>
#include <atomic>
#include <functional>
#include <memory>
#include "AgentDockableForm.h"
#include "AgentKeyBinding.h"
#include "CompilerErrorFixer.h"
//---------------------------------------------------------------------------

class TCppAgentWizard : public Toolsapi::TNotifierObject, public Toolsapi::IOTAWizard
{
private:
    Vcl::Actnlist::TAction* FMenuAction;
    Vcl::Menus::TMenuItem* FMenuItem;
    System::Classes::TComponent* FMenuWatcher;
    Vcl::Extctrls::TTimer* FDeferredInitTimer;
    int FDeferredRetryCount;
    bool FIDEBindingsInitialized;
    bool FShutdownStarted;
    std::shared_ptr<std::atomic<bool>> FAliveFlag;
    std::function<void()> FOnDestroyedCallback;

    Toolsapi::_di_IOTAMessageGroup FMessageGroup;
    TAgentDockableForm* FDockableForm;
    Toolsapi::_di_INTACustomDockableForm FDockableFormIntf;
    Toolsapi::_di_IOTAKeyboardBinding FKeyboardBindingIntf;
    int FKeyboardBindingIndex;
    std::shared_ptr<TCompilerErrorFixer> FErrorFixer;

    bool __fastcall IsIDEUIMenuReady() const;
    void __fastcall StopDeferredInitTimer();
    void __fastcall StartDeferredInitTimer();
    void __fastcall OnDeferredInitTimer(System::TObject* Sender);
    void __fastcall TryCompleteIDEInitialization();
    void __fastcall CompleteIDEInitialization();

    void __fastcall RegisterToolsMenuItem();
    void __fastcall UnregisterToolsMenuItem();
    void __fastcall RegisterDockablePanel();
    void __fastcall UnregisterDockablePanel();
    void __fastcall RegisterKeyboardBinding();
    void __fastcall UnregisterKeyboardBinding();
    void __fastcall RegisterErrorFixer();
    void __fastcall UnregisterErrorFixer();
    void __fastcall LogStartupMessage(const System::UnicodeString& AText);
    void __fastcall OnOpenAgentMenuClick(System::TObject* Sender);
    void __fastcall OnInlineSendToChat(const TEditorContext& ACtx, const System::UnicodeString& APrompt);
    void __fastcall OnFixErrorAtCursorRequested();

public:
    __fastcall TCppAgentWizard();
    __fastcall virtual ~TCppAgentWizard();

    void __fastcall ScheduleDeferredIDEInit(
        const std::shared_ptr<std::atomic<bool>>& AExternalAliveFlag = nullptr);
    void __fastcall ShutdownIDEBindings();
    void __fastcall SetOnDestroyedCallback(std::function<void()> ACallback);
    void __fastcall HandleWatchedComponentRemoved(System::Classes::TComponent* AComponent);

    // System::IInterface
    virtual HRESULT __stdcall QueryInterface(const GUID& IID, void** Obj) override;
    virtual ULONG __stdcall AddRef() override;
    virtual ULONG __stdcall Release() override;

    // Toolsapi::IOTANotifier
    virtual void __fastcall AfterSave() override;
    virtual void __fastcall BeforeSave() override;
    virtual void __fastcall Destroyed() override;
    virtual void __fastcall Modified() override;

    // Toolsapi::IOTAWizard
    virtual System::UnicodeString __fastcall GetIDString() override;
    virtual System::UnicodeString __fastcall GetName() override;
    virtual Toolsapi::TWizardState __fastcall GetState() override;
    virtual void __fastcall Execute() override;
};

//---------------------------------------------------------------------------
#endif
