//---------------------------------------------------------------------------
#pragma hdrstop

#include "CppAgentWizard.h"
#include <System.SysUtils.hpp>
#include <Vcl.Forms.hpp>
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

namespace
{
    class TWizardLifecycleWatcher : public System::Classes::TComponent
    {
    private:
        TCppAgentWizard* FOwnerWizard;

    protected:
        virtual void __fastcall Notification(
            System::Classes::TComponent* AComponent,
            System::Classes::TOperation Operation) override
        {
            System::Classes::TComponent::Notification(AComponent, Operation);
            if (Operation == System::Classes::TOperation::opRemove && FOwnerWizard != nullptr)
            {
                FOwnerWizard->HandleWatchedComponentRemoved(AComponent);
            }
        }

    public:
        __fastcall TWizardLifecycleWatcher(
            System::Classes::TComponent* AOwner,
            TCppAgentWizard* AWizard)
            : System::Classes::TComponent(AOwner)
            , FOwnerWizard(AWizard)
        {
        }

        void __fastcall DetachWizard()
        {
            FOwnerWizard = nullptr;
        }
    };

    Vcl::Menus::TMenuItem* __fastcall FindMenuItemByName(
        Vcl::Menus::TMenuItem* AParent,
        const System::UnicodeString& AName)
    {
        if (AParent == nullptr)
        {
            return nullptr;
        }

        if (System::Sysutils::SameText(AParent->Name, AName))
        {
            return AParent;
        }

        for (int i = 0; i < AParent->Count; ++i)
        {
            if (Vcl::Menus::TMenuItem* found = FindMenuItemByName(AParent->Items[i], AName))
            {
                return found;
            }
        }

        return nullptr;
    }

    Vcl::Menus::TMenuItem* __fastcall FindToolsMenu(Vcl::Menus::TMainMenu* AMainMenu)
    {
        if (AMainMenu == nullptr || AMainMenu->Items == nullptr)
        {
            return nullptr;
        }

        if (Vcl::Menus::TMenuItem* byName = FindMenuItemByName(AMainMenu->Items, L"ToolsMenu"))
        {
            return byName;
        }

        for (int i = 0; i < AMainMenu->Items->Count; ++i)
        {
            Vcl::Menus::TMenuItem* item = AMainMenu->Items->Items[i];
            if (item == nullptr)
            {
                continue;
            }
            System::UnicodeString cleanCaption = System::Sysutils::StringReplace(
                item->Caption,
                L"&",
                L"",
                System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll).Trim();
            if (System::Sysutils::SameText(cleanCaption, L"Tools"))
            {
                return item;
            }
        }

        return nullptr;
    }
}
//---------------------------------------------------------------------------

__fastcall TCppAgentWizard::TCppAgentWizard()
    : Toolsapi::TNotifierObject()
    , FMenuAction(nullptr)
    , FMenuItem(nullptr)
    , FMenuWatcher(nullptr)
    , FDeferredInitTimer(nullptr)
    , FDeferredRetryCount(0)
    , FIDEBindingsInitialized(false)
    , FShutdownStarted(false)
    , FAliveFlag(std::make_shared<std::atomic<bool>>(true))
    , FDockableForm(nullptr)
    , FKeyboardBindingIndex(-1)
    , FErrorFixer(std::make_shared<TCompilerErrorFixer>())
{
    FMenuWatcher = new TWizardLifecycleWatcher(nullptr, this);
}
//---------------------------------------------------------------------------

__fastcall TCppAgentWizard::~TCppAgentWizard()
{
    ShutdownIDEBindings();

    if (FMenuWatcher != nullptr)
    {
        if (TWizardLifecycleWatcher* watcher = static_cast<TWizardLifecycleWatcher*>(FMenuWatcher))
        {
            watcher->DetachWizard();
        }
        delete FMenuWatcher;
        FMenuWatcher = nullptr;
    }

    if (FOnDestroyedCallback)
    {
        auto cb = std::move(FOnDestroyedCallback);
        FOnDestroyedCallback = nullptr;
        cb();
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::SetOnDestroyedCallback(std::function<void()> ACallback)
{
    FOnDestroyedCallback = std::move(ACallback);
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::HandleWatchedComponentRemoved(System::Classes::TComponent* AComponent)
{
    if (AComponent == FMenuItem)
    {
        FMenuItem = nullptr;
    }
    else if (AComponent == FMenuAction)
    {
        FMenuAction = nullptr;
    }
    else if (AComponent == FDeferredInitTimer)
    {
        FDeferredInitTimer = nullptr;
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::ScheduleDeferredIDEInit(
    const std::shared_ptr<std::atomic<bool>>& AExternalAliveFlag)
{
    if (FShutdownStarted || FIDEBindingsInitialized)
    {
        return;
    }

    std::shared_ptr<std::atomic<bool>> localAlive = FAliveFlag;
    std::shared_ptr<std::atomic<bool>> externalAlive = AExternalAliveFlag;

    System::Classes::TThread::ForceQueue(
        nullptr,
        [this, localAlive, externalAlive]() {
            if (!localAlive || !localAlive->load())
            {
                return;
            }
            if (externalAlive && !externalAlive->load())
            {
                return;
            }
            TryCompleteIDEInitialization();
        });
}
//---------------------------------------------------------------------------

bool __fastcall TCppAgentWizard::IsIDEUIMenuReady() const
{
    if (!Toolsapi::BorlandIDEServices)
    {
        return false;
    }

    if (Vcl::Forms::Application == nullptr ||
        Vcl::Forms::Application->Terminated ||
        Vcl::Forms::Application->MainForm == nullptr)
    {
        return false;
    }

    Toolsapi::_di_INTAServices ntaServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::INTAServices),
            reinterpret_cast<void**>(&ntaServices)) != S_OK ||
        !ntaServices)
    {
        return false;
    }

    Vcl::Menus::TMainMenu* mainMenu = ntaServices->GetMainMenu();
    if (mainMenu == nullptr || FindToolsMenu(mainMenu) == nullptr)
    {
        return false;
    }

    if (ntaServices->GetActionList() == nullptr)
    {
        return false;
    }

    return true;
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::StopDeferredInitTimer()
{
    if (FDeferredInitTimer != nullptr)
    {
        FDeferredInitTimer->Enabled = false;
        FDeferredInitTimer->OnTimer = nullptr;
        if (FMenuWatcher != nullptr)
        {
            FDeferredInitTimer->RemoveFreeNotification(FMenuWatcher);
        }
        delete FDeferredInitTimer;
        FDeferredInitTimer = nullptr;
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::StartDeferredInitTimer()
{
    if (FDeferredInitTimer == nullptr)
    {
        FDeferredInitTimer = new Vcl::Extctrls::TTimer(nullptr);
        FDeferredInitTimer->Enabled = false;
        FDeferredInitTimer->Interval = 150;
        FDeferredInitTimer->OnTimer = OnDeferredInitTimer;
        if (FMenuWatcher != nullptr)
        {
            FDeferredInitTimer->FreeNotification(FMenuWatcher);
        }
    }
    FDeferredInitTimer->Enabled = true;
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::OnDeferredInitTimer(System::TObject* /*Sender*/)
{
    TryCompleteIDEInitialization();
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::TryCompleteIDEInitialization()
{
    if (!FAliveFlag || !FAliveFlag->load() || FShutdownStarted || FIDEBindingsInitialized)
    {
        StopDeferredInitTimer();
        return;
    }

    if (Vcl::Forms::Application != nullptr && Vcl::Forms::Application->Terminated)
    {
        StopDeferredInitTimer();
        return;
    }

    if (!IsIDEUIMenuReady() && FDeferredRetryCount < 40)
    {
        ++FDeferredRetryCount;
        StartDeferredInitTimer();
        return;
    }

    StopDeferredInitTimer();
    CompleteIDEInitialization();
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::CompleteIDEInitialization()
{
    if (FShutdownStarted || FIDEBindingsInitialized)
    {
        return;
    }
    FIDEBindingsInitialized = true;

    try
    {
        RegisterToolsMenuItem();
    }
    catch (const System::Sysutils::Exception& ex)
    {
        LogStartupMessage(L"[CppAgentPlugin] RegisterToolsMenuItem error: " + ex.Message);
    }

    try
    {
        RegisterDockablePanel();
    }
    catch (const System::Sysutils::Exception& ex)
    {
        LogStartupMessage(L"[CppAgentPlugin] RegisterDockablePanel error: " + ex.Message);
    }

    try
    {
        RegisterKeyboardBinding();
    }
    catch (const System::Sysutils::Exception& ex)
    {
        LogStartupMessage(L"[CppAgentPlugin] RegisterKeyboardBinding error: " + ex.Message);
    }

    try
    {
        RegisterErrorFixer();
        LogStartupMessage(L"[CppAgentPlugin] Win64 Design-Time package loaded (Stage 8: Strata, Diff, Web & GitHub Tools ready).");
    }
    catch (const System::Sysutils::Exception& ex)
    {
        LogStartupMessage(L"[CppAgentPlugin] RegisterErrorFixer error: " + ex.Message);
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::ShutdownIDEBindings()
{
    if (FAliveFlag)
    {
        FAliveFlag->store(false);
    }

    StopDeferredInitTimer();

    if (FShutdownStarted)
    {
        return;
    }
    FShutdownStarted = true;
    FIDEBindingsInitialized = false;

    try
    {
        UnregisterErrorFixer();
    }
    catch (...)
    {
    }

    try
    {
        UnregisterKeyboardBinding();
    }
    catch (...)
    {
    }

    try
    {
        UnregisterToolsMenuItem();
    }
    catch (...)
    {
    }

    try
    {
        UnregisterDockablePanel();
    }
    catch (...)
    {
    }

    FMessageGroup = nullptr;
}
//---------------------------------------------------------------------------

HRESULT __stdcall TCppAgentWizard::QueryInterface(const GUID& IID, void** Obj)
{
    if (Obj == nullptr)
    {
        return E_POINTER;
    }

    *Obj = nullptr;

    if (IsEqualGUID(IID, __uuidof(Toolsapi::IOTAWizard)))
    {
        *Obj = static_cast<Toolsapi::IOTAWizard*>(this);
        AddRef();
        return S_OK;
    }

    if (IsEqualGUID(IID, __uuidof(Toolsapi::IOTANotifier)))
    {
        *Obj = static_cast<Toolsapi::IOTANotifier*>(this);
        AddRef();
        return S_OK;
    }

    if (IsEqualGUID(IID, __uuidof(System::IInterface)))
    {
        *Obj = static_cast<System::IInterface*>(static_cast<Toolsapi::IOTAWizard*>(this));
        AddRef();
        return S_OK;
    }

    return Toolsapi::TNotifierObject::QueryInterface(IID, Obj);
}
//---------------------------------------------------------------------------

ULONG __stdcall TCppAgentWizard::AddRef()
{
    return static_cast<ULONG>(Toolsapi::TNotifierObject::_AddRef());
}
//---------------------------------------------------------------------------

ULONG __stdcall TCppAgentWizard::Release()
{
    return static_cast<ULONG>(Toolsapi::TNotifierObject::_Release());
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::AfterSave()
{
    Toolsapi::TNotifierObject::AfterSave();
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::BeforeSave()
{
    Toolsapi::TNotifierObject::BeforeSave();
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::Destroyed()
{
    ShutdownIDEBindings();

    if (FOnDestroyedCallback)
    {
        auto cb = std::move(FOnDestroyedCallback);
        FOnDestroyedCallback = nullptr;
        cb();
    }

    Toolsapi::TNotifierObject::Destroyed();
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::Modified()
{
    Toolsapi::TNotifierObject::Modified();
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TCppAgentWizard::GetIDString()
{
    return L"CppAgentPlugin.Wizard";
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TCppAgentWizard::GetName()
{
    return L"C++ AI Agent";
}
//---------------------------------------------------------------------------

Toolsapi::TWizardState __fastcall TCppAgentWizard::GetState()
{
    Toolsapi::TWizardState state;
    state << Toolsapi::TWizardStateItem::wsEnabled;
    return state;
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::Execute()
{
    if (!FIDEBindingsInitialized && !FShutdownStarted)
    {
        TryCompleteIDEInitialization();
    }

    if (FDockableForm != nullptr)
    {
        FDockableForm->ShowDockableForm();
    }
    else
    {
        LogStartupMessage(L"[CppAgentPlugin] Dockable form is not registered.");
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::OnOpenAgentMenuClick(System::TObject* /*Sender*/)
{
    Execute();
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::RegisterDockablePanel()
{
    if (FDockableForm != nullptr || !Toolsapi::BorlandIDEServices)
    {
        return;
    }

    Toolsapi::_di_INTAServices ntaServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::INTAServices),
            reinterpret_cast<void**>(&ntaServices)) != S_OK ||
        !ntaServices)
    {
        return;
    }

    FDockableForm = new TAgentDockableForm();
    FDockableForm->SetErrorFixer(FErrorFixer);
    if (FDockableForm->QueryInterface(
            __uuidof(Toolsapi::INTACustomDockableForm),
            reinterpret_cast<void**>(&FDockableFormIntf)) == S_OK &&
        FDockableFormIntf)
    {
        ntaServices->RegisterDockableForm(FDockableFormIntf);
        FDockableForm->InitializeAfterRegister();
    }
    else
    {
        delete FDockableForm;
        FDockableForm = nullptr;
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::UnregisterDockablePanel()
{
    if (FDockableFormIntf && Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_INTAServices ntaServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::INTAServices),
                reinterpret_cast<void**>(&ntaServices)) == S_OK &&
            ntaServices)
        {
            ntaServices->UnregisterDockableForm(FDockableFormIntf);
        }
    }

    if (FDockableForm != nullptr)
    {
        FDockableForm->CleanupBeforeUnload();
    }

    FDockableFormIntf = nullptr;
    FDockableForm = nullptr;
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::RegisterKeyboardBinding()
{
    if (!Toolsapi::BorlandIDEServices || FKeyboardBindingIndex != -1)
    {
        return;
    }

    Toolsapi::_di_IOTAKeyboardServices kbServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::IOTAKeyboardServices),
            reinterpret_cast<void**>(&kbServices)) != S_OK ||
        !kbServices)
    {
        return;
    }

    TAgentKeyBinding* kbObj = new TAgentKeyBinding(
        [this](const TEditorContext& ctx, const System::UnicodeString& prompt) {
            OnInlineSendToChat(ctx, prompt);
        });

    if (kbObj->QueryInterface(
            __uuidof(Toolsapi::IOTAKeyboardBinding),
            reinterpret_cast<void**>(&FKeyboardBindingIntf)) == S_OK &&
        FKeyboardBindingIntf)
    {
        FKeyboardBindingIndex = kbServices->AddKeyboardBinding(FKeyboardBindingIntf);
    }
    else
    {
        delete kbObj;
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::UnregisterKeyboardBinding()
{
    if (FKeyboardBindingIndex != -1 && Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAKeyboardServices kbServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAKeyboardServices),
                reinterpret_cast<void**>(&kbServices)) == S_OK &&
            kbServices)
        {
            kbServices->RemoveKeyboardBinding(FKeyboardBindingIndex);
        }
    }

    FKeyboardBindingIndex = -1;
    FKeyboardBindingIntf = nullptr;
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::OnInlineSendToChat(
    const TEditorContext& ACtx,
    const System::UnicodeString& APrompt)
{
    Execute();

    if (FDockableForm == nullptr)
    {
        return;
    }

    if (TAgentChatPanel* panel = FDockableForm->GetChatPanel())
    {
        const System::UnicodeString header =
            L"Inline Context (" + System::Sysutils::ExtractFileName(ACtx.FilePath) +
            L":" + System::Sysutils::IntToStr(ACtx.CursorLine) + L")";

        System::UnicodeString body;
        if (!APrompt.Trim().IsEmpty())
        {
            body += L"Prompt: " + APrompt.Trim() + L"\r\n\r\n";
        }
        if (ACtx.HasSelection)
        {
            body += L"[Selection]\r\n" + ACtx.SelectedText + L"\r\n\r\n";
        }
        body += L"[Context 50 before / 20 after]\r\n" + ACtx.SurroundingSnippet;

        panel->InjectEditorContext(header, body);
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::RegisterErrorFixer()
{
    if (!FErrorFixer)
    {
        FErrorFixer = std::make_shared<TCompilerErrorFixer>();
    }

    FErrorFixer->SetOnFixAtCursorRequested([this]() {
        OnFixErrorAtCursorRequested();
    });
    FErrorFixer->SetOnLogCallback([this](const System::UnicodeString& text) {
        if (FDockableForm != nullptr)
        {
            if (TAgentChatPanel* panel = FDockableForm->GetChatPanel())
            {
                panel->AppendLog(text);
            }
        }
    });
    FErrorFixer->Initialize();

    if (FDockableForm != nullptr)
    {
        FDockableForm->SetErrorFixer(FErrorFixer);
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::UnregisterErrorFixer()
{
    if (FErrorFixer)
    {
        FErrorFixer->Shutdown();
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::OnFixErrorAtCursorRequested()
{
    Execute();
    if (FDockableForm == nullptr)
    {
        return;
    }

    if (TAgentChatPanel* panel = FDockableForm->GetChatPanel())
    {
        panel->FixErrorAtCursor();
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::RegisterToolsMenuItem()
{
    if (FMenuItem != nullptr || FMenuAction != nullptr || !Toolsapi::BorlandIDEServices)
    {
        return;
    }

    Toolsapi::_di_INTAServices ntaServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::INTAServices),
            reinterpret_cast<void**>(&ntaServices)) != S_OK ||
        !ntaServices)
    {
        return;
    }

    Vcl::Menus::TMainMenu* mainMenu = ntaServices->GetMainMenu();
    Vcl::Menus::TMenuItem* toolsMenu = FindToolsMenu(mainMenu);

    if (toolsMenu != nullptr)
    {
        if (Vcl::Menus::TMenuItem* existingItem = FindMenuItemByName(toolsMenu, L"CppAgentToolsMenuItem"))
        {
            if (existingItem->Parent != nullptr)
            {
                existingItem->Parent->Remove(existingItem);
            }
            delete existingItem;
        }
    }

    FMenuAction = new Vcl::Actnlist::TAction(nullptr);
    FMenuAction->Caption = L"C++ AI Agent";
    FMenuAction->Name = L"CppAgentOpenAction";
    FMenuAction->Category = L"Tools";
    FMenuAction->OnExecute = OnOpenAgentMenuClick;
    if (FMenuWatcher != nullptr)
    {
        FMenuAction->FreeNotification(FMenuWatcher);
    }

    if (Vcl::Actnlist::TCustomActionList* ideActions = ntaServices->GetActionList())
    {
        FMenuAction->ActionList = ideActions;
    }

    FMenuItem = new Vcl::Menus::TMenuItem(nullptr);
    FMenuItem->Name = L"CppAgentToolsMenuItem";
    FMenuItem->Action = FMenuAction;
    if (FMenuWatcher != nullptr)
    {
        FMenuItem->FreeNotification(FMenuWatcher);
    }

    const System::UnicodeString targetParentName =
        (toolsMenu != nullptr && !toolsMenu->Name.IsEmpty())
            ? toolsMenu->Name
            : System::UnicodeString(L"ToolsMenu");
    ntaServices->AddActionMenu(targetParentName, FMenuAction, FMenuItem, true, true);

    if (FMenuItem->Parent == nullptr && toolsMenu != nullptr)
    {
        toolsMenu->Add(FMenuItem);
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::UnregisterToolsMenuItem()
{
    if (FMenuItem != nullptr)
    {
        if (FMenuWatcher != nullptr)
        {
            FMenuItem->RemoveFreeNotification(FMenuWatcher);
        }
        FMenuItem->Action = nullptr;
        if (FMenuItem->Parent != nullptr)
        {
            FMenuItem->Parent->Remove(FMenuItem);
        }
        delete FMenuItem;
        FMenuItem = nullptr;
    }

    if (FMenuAction != nullptr)
    {
        if (FMenuWatcher != nullptr)
        {
            FMenuAction->RemoveFreeNotification(FMenuWatcher);
        }
        FMenuAction->OnExecute = nullptr;
        FMenuAction->ActionList = nullptr;
        delete FMenuAction;
        FMenuAction = nullptr;
    }
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::LogStartupMessage(const System::UnicodeString& AText)
{
    if (!Toolsapi::BorlandIDEServices)
    {
        return;
    }

    Toolsapi::_di_IOTAMessageServices msgServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::IOTAMessageServices),
            reinterpret_cast<void**>(&msgServices)) != S_OK ||
        !msgServices)
    {
        return;
    }

    if (!FMessageGroup)
    {
        const System::UnicodeString groupName = L"C++ AI Agent";
        FMessageGroup = msgServices->GetGroup(groupName);
        if (!FMessageGroup)
        {
            FMessageGroup = msgServices->AddMessageGroup(groupName);
        }
    }

    if (FMessageGroup)
    {
        msgServices->AddTitleMessage(AText, FMessageGroup);
        msgServices->ShowMessageView(FMessageGroup);
    }
    else
    {
        msgServices->AddTitleMessage(AText, Toolsapi::_di_IOTAMessageGroup());
    }
}
//---------------------------------------------------------------------------
