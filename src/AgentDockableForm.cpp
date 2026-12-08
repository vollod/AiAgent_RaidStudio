//---------------------------------------------------------------------------
#pragma hdrstop

#include "AgentDockableForm.h"
#include <DockForm.hpp>
#include <Vcl.Controls.hpp>
#include <algorithm>
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

class TDockHostWatcher : public System::Classes::TComponent
{
private:
    struct TLayoutGuard
    {
        bool& Flag;
        explicit TLayoutGuard(bool& AFlag) : Flag(AFlag) { Flag = true; }
        ~TLayoutGuard() { Flag = false; }
    };

    TAgentDockableForm* FOwnerAdapter;
    Vcl::Forms::TCustomForm* FWatchedForm;
    Vcl::Forms::TCustomFrame* FWatchedFrame;
    Vcl::Forms::TForm* FPublicForm;
    Vcl::Forms::TFrame* FPublicFrame;
    System::Classes::TNotifyEvent FPrevFormOnShow;
    System::Classes::TNotifyEvent FPrevFormOnResize;
    System::Classes::TNotifyEvent FPrevFrameOnResize;
    bool FHookedFormEvents;
    bool FHookedFrameResize;
    bool FHandlingLayout;

    void __fastcall TriggerLayoutReady()
    {
        if (FHandlingLayout || FOwnerAdapter == nullptr)
        {
            return;
        }
        TLayoutGuard guard(FHandlingLayout);
        FOwnerAdapter->EnsureHostLayoutReady();
    }

    void __fastcall HandleFormShow(System::TObject* Sender)
    {
        if (FPrevFormOnShow != nullptr)
        {
            FPrevFormOnShow(Sender);
        }
        TriggerLayoutReady();
    }

    void __fastcall HandleFormResize(System::TObject* Sender)
    {
        if (FPrevFormOnResize != nullptr)
        {
            FPrevFormOnResize(Sender);
        }
        TriggerLayoutReady();
    }

    void __fastcall HandleFrameResize(System::TObject* Sender)
    {
        if (FPrevFrameOnResize != nullptr)
        {
            FPrevFrameOnResize(Sender);
        }
        TriggerLayoutReady();
    }

protected:
    virtual void __fastcall Notification(
        System::Classes::TComponent* AComponent,
        System::Classes::TOperation Operation) override
    {
        System::Classes::TComponent::Notification(AComponent, Operation);
        if (Operation == System::Classes::TOperation::opRemove)
        {
            if (AComponent == FWatchedForm)
            {
                FWatchedForm = nullptr;
                FPublicForm = nullptr;
                FPrevFormOnShow = nullptr;
                FPrevFormOnResize = nullptr;
                FHookedFormEvents = false;
            }
            if (AComponent == FWatchedFrame)
            {
                FWatchedFrame = nullptr;
                FPublicFrame = nullptr;
                FPrevFrameOnResize = nullptr;
                FHookedFrameResize = false;
            }
        }
    }

public:
    __fastcall TDockHostWatcher(System::Classes::TComponent* AOwner, TAgentDockableForm* AAdapter)
        : System::Classes::TComponent(AOwner)
        , FOwnerAdapter(AAdapter)
        , FWatchedForm(nullptr)
        , FWatchedFrame(nullptr)
        , FPublicForm(nullptr)
        , FPublicFrame(nullptr)
        , FPrevFormOnShow(nullptr)
        , FPrevFormOnResize(nullptr)
        , FPrevFrameOnResize(nullptr)
        , FHookedFormEvents(false)
        , FHookedFrameResize(false)
        , FHandlingLayout(false)
    {
    }

    __fastcall virtual ~TDockHostWatcher()
    {
        Detach();
    }

    void __fastcall Attach(
        Vcl::Forms::TCustomForm* AForm,
        Vcl::Forms::TCustomFrame* AFrame)
    {
        if (FWatchedForm == AForm && FWatchedFrame == AFrame)
        {
            return;
        }

        Detach();

        FWatchedForm = AForm;
        FWatchedFrame = AFrame;

        if (FWatchedForm != nullptr)
        {
            FWatchedForm->FreeNotification(this);
            FPublicForm = dynamic_cast<Vcl::Forms::TForm*>(FWatchedForm);
            if (FPublicForm != nullptr)
            {
                FPrevFormOnShow = FPublicForm->OnShow;
                FPublicForm->OnShow = HandleFormShow;
                FPrevFormOnResize = FPublicForm->OnResize;
                FPublicForm->OnResize = HandleFormResize;
                FHookedFormEvents = true;
            }
        }

        if (FWatchedFrame != nullptr)
        {
            FWatchedFrame->FreeNotification(this);
            FPublicFrame = dynamic_cast<Vcl::Forms::TFrame*>(FWatchedFrame);
            if (FPublicFrame != nullptr)
            {
                FPrevFrameOnResize = FPublicFrame->OnResize;
                FPublicFrame->OnResize = HandleFrameResize;
                FHookedFrameResize = true;
            }
        }
    }

    void __fastcall Detach()
    {
        if (FWatchedForm != nullptr)
        {
            if (FPublicForm != nullptr && FHookedFormEvents)
            {
                FPublicForm->OnShow = FPrevFormOnShow;
                FPublicForm->OnResize = FPrevFormOnResize;
            }
            FWatchedForm->RemoveFreeNotification(this);
        }

        if (FWatchedFrame != nullptr)
        {
            if (FPublicFrame != nullptr && FHookedFrameResize)
            {
                FPublicFrame->OnResize = FPrevFrameOnResize;
            }
            FWatchedFrame->RemoveFreeNotification(this);
        }

        FWatchedForm = nullptr;
        FWatchedFrame = nullptr;
        FPublicForm = nullptr;
        FPublicFrame = nullptr;
        FPrevFormOnShow = nullptr;
        FPrevFormOnResize = nullptr;
        FPrevFrameOnResize = nullptr;
        FHookedFormEvents = false;
        FHookedFrameResize = false;
    }

    void __fastcall ClearAdapter()
    {
        FOwnerAdapter = nullptr;
        Detach();
    }
};

namespace
{
    void __fastcall LogDockDiagnostic(const System::UnicodeString& AText)
    {
        if (!Toolsapi::BorlandIDEServices)
        {
            return;
        }

        Toolsapi::_di_IOTAMessageServices msgServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAMessageServices),
                reinterpret_cast<void**>(&msgServices)) == S_OK &&
            msgServices)
        {
            Toolsapi::_di_IOTAMessageGroup group = msgServices->GetGroup(L"C++ AI Agent");
            if (!group)
            {
                group = msgServices->AddMessageGroup(L"C++ AI Agent");
            }
            msgServices->AddTitleMessage(AText, group);
            msgServices->ShowMessageView(group);
        }
    }
}

__fastcall TAgentDockableForm::TAgentDockableForm()
    : Toolsapi::TNotifierObject()
    , FHostForm(nullptr)
    , FHostFrame(nullptr)
    , FChatPanel(nullptr)
    , FHostWatcher(nullptr)
    , FAliveFlag(std::make_shared<std::atomic<bool>>(true))
    , FThemeNotifierIndex(-1)
{
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::InitializeAfterRegister()
{
    RegisterThemeNotifier();
}
//---------------------------------------------------------------------------

__fastcall TAgentDockableForm::~TAgentDockableForm()
{
    CleanupBeforeUnload();
}
//---------------------------------------------------------------------------

HRESULT __stdcall TAgentDockableForm::QueryInterface(const GUID& IID, void** Obj)
{
    if (Obj == nullptr)
    {
        return E_POINTER;
    }

    *Obj = nullptr;

    if (IsEqualGUID(IID, __uuidof(Toolsapi::INTACustomDockableForm)))
    {
        *Obj = static_cast<Toolsapi::INTACustomDockableForm*>(this);
        AddRef();
        return S_OK;
    }

    if (IsEqualGUID(IID, __uuidof(Toolsapi::INTAIDEThemingServicesNotifier)))
    {
        *Obj = static_cast<Toolsapi::INTAIDEThemingServicesNotifier*>(this);
        AddRef();
        return S_OK;
    }

    if (IsEqualGUID(IID, __uuidof(Toolsapi::IOTANotifier)))
    {
        *Obj = static_cast<Toolsapi::IOTANotifier*>(
            static_cast<Toolsapi::INTAIDEThemingServicesNotifier*>(this));
        AddRef();
        return S_OK;
    }

    if (IsEqualGUID(IID, __uuidof(System::IInterface)))
    {
        *Obj = static_cast<System::IInterface*>(
            static_cast<Toolsapi::INTACustomDockableForm*>(this));
        AddRef();
        return S_OK;
    }

    return Toolsapi::TNotifierObject::QueryInterface(IID, Obj);
}
//---------------------------------------------------------------------------

ULONG __stdcall TAgentDockableForm::AddRef()
{
    return static_cast<ULONG>(Toolsapi::TNotifierObject::_AddRef());
}
//---------------------------------------------------------------------------

ULONG __stdcall TAgentDockableForm::Release()
{
    return static_cast<ULONG>(Toolsapi::TNotifierObject::_Release());
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::AfterSave()
{
    Toolsapi::TNotifierObject::AfterSave();
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::BeforeSave()
{
    Toolsapi::TNotifierObject::BeforeSave();
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::Destroyed()
{
    CleanupBeforeUnload();
    Toolsapi::TNotifierObject::Destroyed();
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::Modified()
{
    Toolsapi::TNotifierObject::Modified();
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TAgentDockableForm::GetCaption()
{
    return L"C++ AI Agent";
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TAgentDockableForm::GetIdentifier()
{
    return L"CppAgentPlugin.DockableChatForm";
}
//---------------------------------------------------------------------------

Vcl::Forms::TCustomFrameClass __fastcall TAgentDockableForm::GetFrameClass()
{
    // В VCL TCustomFrame::Create проверяет (ClassType <> TFrame),
    // поэтому только сам TFrame пропускает InitInheritedComponent и не ищет .dfm
    return __classid(Vcl::Forms::TFrame);
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::AttachHostEvents()
{
    if (FHostFrame == nullptr && FHostForm == nullptr)
    {
        return;
    }

    TDockHostWatcher* watcher = static_cast<TDockHostWatcher*>(FHostWatcher);
    if (watcher == nullptr)
    {
        System::Classes::TComponent* watcherOwner =
            (FHostFrame != nullptr)
                ? static_cast<System::Classes::TComponent*>(FHostFrame)
                : static_cast<System::Classes::TComponent*>(FHostForm);
        watcher = new TDockHostWatcher(watcherOwner, this);
        FHostWatcher = watcher;
    }

    watcher->Attach(FHostForm, FHostFrame);
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::DetachHostEvents()
{
    if (FHostWatcher != nullptr)
    {
        TDockHostWatcher* watcher = static_cast<TDockHostWatcher*>(FHostWatcher);
        watcher->ClearAdapter();
        FHostWatcher = nullptr;
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::CreateChatPanelInstance()
{
    if (FHostFrame == nullptr || FChatPanel != nullptr)
    {
        return;
    }

    FChatPanel = new TAgentChatPanel(FHostFrame);
    FChatPanel->Align = Vcl::Controls::TAlign::alClient;
    FChatPanel->Visible = true;
    if (FErrorFixer)
    {
        FChatPanel->SetErrorFixer(FErrorFixer);
    }
    FChatPanel->SetOnDestroyedCallback([this]() {
        FChatPanel = nullptr;
        DetachHostEvents();
        FHostFrame = nullptr;
        FHostForm = nullptr;
    });
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::EnsureHostLayoutReady()
{
    if (FHostFrame == nullptr)
    {
        return;
    }

    if (FHostForm == nullptr)
    {
        if (Vcl::Forms::TCustomForm* detectedForm = Vcl::Forms::GetParentForm(FHostFrame))
        {
            FHostForm = detectedForm;
            AttachHostEvents();
        }
    }

    Vcl::Controls::TControl* hostFormCtrl = FHostForm;
    if (hostFormCtrl != nullptr)
    {
        if (hostFormCtrl->ClientWidth <= 0 || hostFormCtrl->ClientHeight <= 0)
        {
            if (hostFormCtrl->Width < 420)
            {
                hostFormCtrl->Width = 420;
            }
            if (hostFormCtrl->Height < 640)
            {
                hostFormCtrl->Height = 640;
            }
        }
    }

    FHostFrame->Align = Vcl::Controls::TAlign::alClient;
    FHostFrame->Visible = true;
    if (hostFormCtrl != nullptr)
    {
        if (FHostFrame->ClientWidth <= 0 && hostFormCtrl->ClientWidth > 0)
        {
            FHostFrame->Width = hostFormCtrl->ClientWidth;
        }
        if (FHostFrame->ClientHeight <= 0 && hostFormCtrl->ClientHeight > 0)
        {
            FHostFrame->Height = hostFormCtrl->ClientHeight;
        }
    }

    if (FChatPanel == nullptr)
    {
        CreateChatPanelInstance();
    }

    if (FChatPanel != nullptr)
    {
        const bool hostWindowReady =
            FHostFrame->HandleAllocated() ||
            (FHostForm != nullptr &&
             (FHostForm->HandleAllocated() || (hostFormCtrl != nullptr && hostFormCtrl->Visible)));

        if (hostWindowReady)
        {
            if (FChatPanel->Parent != FHostFrame)
            {
                FChatPanel->Parent = FHostFrame;
            }
            FChatPanel->EnsureUIBuilt();
            FChatPanel->Align = Vcl::Controls::TAlign::alClient;
            FChatPanel->Visible = true;
            FChatPanel->Realign();
        }
    }

    FHostFrame->Realign();
    if (FHostForm != nullptr)
    {
        FHostForm->Realign();
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::ScheduleDeferredLayoutReady()
{
    std::shared_ptr<std::atomic<bool>> aliveFlag = FAliveFlag;
    System::Classes::TThread::ForceQueue(
        nullptr,
        [this, aliveFlag]() {
            if (aliveFlag && !aliveFlag->load())
            {
                return;
            }
            try
            {
                EnsureHostLayoutReady();
            }
            catch (const System::Sysutils::Exception& ex)
            {
                LogDockDiagnostic(L"[DeferredDockLayout] " + ex.Message);
            }
        });
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::FrameCreated(Vcl::Forms::TCustomFrame* AFrame)
{
    try
    {
        FHostFrame = AFrame;
        if (FHostFrame == nullptr)
        {
            return;
        }

        FHostFrame->Align = Vcl::Controls::TAlign::alClient;
        FHostFrame->Visible = true;

        if (Vcl::Forms::TCustomForm* parentForm = Vcl::Forms::GetParentForm(FHostFrame))
        {
            FHostForm = parentForm;
        }

        AttachHostEvents();
        CreateChatPanelInstance();

        // Назначаем Parent сразу, если у хост-формы/фрейма уже есть окно; иначе
        // привязка выполнится отложенно после завершения CreateDockableForm и в OnShow/OnResize
        if (FHostFrame->HandleAllocated() ||
            (FHostForm != nullptr && FHostForm->HandleAllocated()))
        {
            EnsureHostLayoutReady();
        }
        else
        {
            ScheduleDeferredLayoutReady();
        }
    }
    catch (const System::Sysutils::Exception& ex)
    {
        LogDockDiagnostic(L"[FrameCreated] " + ex.Message);
        ScheduleDeferredLayoutReady();
    }
}
//---------------------------------------------------------------------------

Vcl::Actnlist::TCustomActionList* __fastcall TAgentDockableForm::GetMenuActionList()
{
    return nullptr;
}
//---------------------------------------------------------------------------

Vcl::Imglist::TCustomImageList* __fastcall TAgentDockableForm::GetMenuImageList()
{
    return nullptr;
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::CustomizePopupMenu(Vcl::Menus::TPopupMenu* /*PopupMenu*/)
{
}
//---------------------------------------------------------------------------

Vcl::Actnlist::TCustomActionList* __fastcall TAgentDockableForm::GetToolBarActionList()
{
    return nullptr;
}
//---------------------------------------------------------------------------

Vcl::Imglist::TCustomImageList* __fastcall TAgentDockableForm::GetToolBarImageList()
{
    return nullptr;
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::CustomizeToolBar(Vcl::Comctrls::TToolBar* /*ToolBar*/)
{
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::SaveWindowState(
    System::Inifiles::TCustomIniFile* /*Desktop*/,
    const System::UnicodeString /*Section*/,
    bool /*IsProject*/)
{
    // Позицию и состояние стыковки автоматически сохраняет хост TDockableForm самой IDE
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::LoadWindowState(
    System::Inifiles::TCustomIniFile* /*Desktop*/,
    const System::UnicodeString /*Section*/)
{
}
//---------------------------------------------------------------------------

Designintf::TEditState __fastcall TAgentDockableForm::GetEditState()
{
    if (FChatPanel != nullptr)
    {
        return FChatPanel->GetHostEditState();
    }
    return Designintf::TEditState();
}
//---------------------------------------------------------------------------

bool __fastcall TAgentDockableForm::EditAction(Designintf::TEditAction Action)
{
    if (FChatPanel != nullptr)
    {
        return FChatPanel->ExecuteHostEditAction(Action);
    }
    return false;
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::ChangingTheme()
{
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::ChangedTheme()
{
    if (FChatPanel != nullptr)
    {
        FChatPanel->RefreshThemeColors();
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::ShowDockableForm()
{
    if (FHostForm == nullptr && Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_INTAServices ntaServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::INTAServices),
                reinterpret_cast<void**>(&ntaServices)) == S_OK &&
            ntaServices)
        {
            Toolsapi::_di_INTACustomDockableForm selfIntf;
            if (QueryInterface(
                    __uuidof(Toolsapi::INTACustomDockableForm),
                    reinterpret_cast<void**>(&selfIntf)) == S_OK &&
                selfIntf)
            {
                try
                {
                    FHostForm = ntaServices->CreateDockableForm(selfIntf);
                }
                catch (const System::Sysutils::Exception& ex)
                {
                    LogDockDiagnostic(L"[CreateDockableForm] " + ex.Message);
                    throw;
                }
            }
        }
    }

    if (FHostForm != nullptr)
    {
        AttachHostEvents();
        EnsureHostLayoutReady();

        if (Dockform::TDockableForm* dockForm = dynamic_cast<Dockform::TDockableForm*>(FHostForm))
        {
            dockForm->ForceShow();
        }
        else
        {
            FHostForm->Show();
            FHostForm->BringToFront();
        }

        EnsureHostLayoutReady();

        if (FChatPanel != nullptr)
        {
            FChatPanel->FocusPromptInput();
        }
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::RegisterThemeNotifier()
{
    if (!Toolsapi::BorlandIDEServices || FThemeNotifierIndex != -1)
    {
        return;
    }

    Toolsapi::_di_IOTAIDEThemingServices themeServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::IOTAIDEThemingServices),
            reinterpret_cast<void**>(&themeServices)) == S_OK &&
        themeServices)
    {
        Toolsapi::_di_INTAIDEThemingServicesNotifier notifierIntf;
        if (QueryInterface(
                __uuidof(Toolsapi::INTAIDEThemingServicesNotifier),
                reinterpret_cast<void**>(&notifierIntf)) == S_OK &&
            notifierIntf)
        {
            FThemeNotifierIndex = themeServices->AddNotifier(notifierIntf);
        }
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::UnregisterThemeNotifier()
{
    if (FThemeNotifierIndex != -1 && Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAIDEThemingServices themeServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAIDEThemingServices),
                reinterpret_cast<void**>(&themeServices)) == S_OK &&
            themeServices)
        {
            themeServices->RemoveNotifier(FThemeNotifierIndex);
        }
    }
    FThemeNotifierIndex = -1;
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::CleanupBeforeUnload()
{
    if (FAliveFlag)
    {
        FAliveFlag->store(false);
    }
    DetachHostEvents();
    UnregisterThemeNotifier();
    if (FChatPanel != nullptr)
    {
        FChatPanel->SetOnDestroyedCallback(nullptr);
    }
    FChatPanel = nullptr;
    FHostFrame = nullptr;
    FHostForm = nullptr;
}
//---------------------------------------------------------------------------

void __fastcall TAgentDockableForm::SetErrorFixer(const std::shared_ptr<TCompilerErrorFixer>& AErrorFixer)
{
    FErrorFixer = AErrorFixer;
    if (FChatPanel != nullptr)
    {
        FChatPanel->SetErrorFixer(FErrorFixer);
    }
}
//---------------------------------------------------------------------------

TAgentChatPanel* __fastcall TAgentDockableForm::GetChatPanel() const
{
    return FChatPanel;
}
//---------------------------------------------------------------------------
