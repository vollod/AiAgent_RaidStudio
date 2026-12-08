//---------------------------------------------------------------------------
#pragma hdrstop

#include "CppAgentWizard.h"
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

__fastcall TCppAgentWizard::TCppAgentWizard()
    : Toolsapi::TNotifierObject()
    , FMenuAction(nullptr)
    , FMenuItem(nullptr)
    , FDockableForm(nullptr)
    , FKeyboardBindingIndex(-1)
    , FErrorFixer(std::make_shared<TCompilerErrorFixer>())
{
    RegisterToolsMenuItem();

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

__fastcall TCppAgentWizard::~TCppAgentWizard()
{
    UnregisterErrorFixer();
    UnregisterKeyboardBinding();
    UnregisterToolsMenuItem();
    UnregisterDockablePanel();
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
    UnregisterErrorFixer();
    UnregisterKeyboardBinding();
    UnregisterToolsMenuItem();
    UnregisterDockablePanel();
    FMessageGroup = nullptr;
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
    if (!Toolsapi::BorlandIDEServices)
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
    if (!Toolsapi::BorlandIDEServices)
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

    FMenuAction = new Vcl::Actnlist::TAction(nullptr);
    FMenuAction->Caption = L"C++ AI Agent";
    FMenuAction->Name = L"CppAgentOpenAction";
    FMenuAction->Category = L"Tools";
    FMenuAction->OnExecute = OnOpenAgentMenuClick;

    if (Vcl::Actnlist::TCustomActionList* ideActions = ntaServices->GetActionList())
    {
        FMenuAction->ActionList = ideActions;
    }

    FMenuItem = new Vcl::Menus::TMenuItem(nullptr);
    FMenuItem->Name = L"CppAgentToolsMenuItem";
    FMenuItem->Action = FMenuAction;

    ntaServices->AddActionMenu(L"ToolsMenu", FMenuAction, FMenuItem, true, true);
}
//---------------------------------------------------------------------------

void __fastcall TCppAgentWizard::UnregisterToolsMenuItem()
{
    if (FMenuItem != nullptr)
    {
        if (FMenuItem->Parent != nullptr)
        {
            FMenuItem->Parent->Remove(FMenuItem);
        }
        delete FMenuItem;
        FMenuItem = nullptr;
    }

    if (FMenuAction != nullptr)
    {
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
