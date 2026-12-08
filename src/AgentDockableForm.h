//---------------------------------------------------------------------------
#ifndef AgentDockableFormH
#define AgentDockableFormH
//---------------------------------------------------------------------------
#include <System.Classes.hpp>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#include <ToolsAPI.hpp>
#pragma clang diagnostic pop
#include <Vcl.Forms.hpp>
#include <Vcl.ActnList.hpp>
#include <Vcl.ImgList.hpp>
#include <Vcl.Menus.hpp>
#include <Vcl.ComCtrls.hpp>
#include <System.IniFiles.hpp>
#include <atomic>
#include <memory>
#include "AgentChatPanel.h"
#include "CompilerErrorFixer.h"
//---------------------------------------------------------------------------

class TAgentDockableForm
    : public Toolsapi::TNotifierObject
    , public Toolsapi::INTACustomDockableForm
    , public Toolsapi::INTAIDEThemingServicesNotifier
{
private:
    Vcl::Forms::TCustomForm* FHostForm;
    Vcl::Forms::TCustomFrame* FHostFrame;
    TAgentChatPanel* FChatPanel;
    System::Classes::TComponent* FHostWatcher;
    std::shared_ptr<TCompilerErrorFixer> FErrorFixer;
    std::shared_ptr<std::atomic<bool>> FAliveFlag;
    int FThemeNotifierIndex;

    void __fastcall RegisterThemeNotifier();
    void __fastcall UnregisterThemeNotifier();
    void __fastcall AttachHostEvents();
    void __fastcall DetachHostEvents();
    void __fastcall CreateChatPanelInstance();
    void __fastcall ScheduleDeferredLayoutReady();

public:
    __fastcall TAgentDockableForm();
    __fastcall virtual ~TAgentDockableForm();

    void __fastcall InitializeAfterRegister();
    void __fastcall ShowDockableForm();
    void __fastcall CleanupBeforeUnload();
    void __fastcall EnsureHostLayoutReady();
    void __fastcall SetErrorFixer(const std::shared_ptr<TCompilerErrorFixer>& AErrorFixer);
    TAgentChatPanel* __fastcall GetChatPanel() const;

    // System::IInterface
    virtual HRESULT __stdcall QueryInterface(const GUID& IID, void** Obj) override;
    virtual ULONG __stdcall AddRef() override;
    virtual ULONG __stdcall Release() override;

    // Toolsapi::IOTANotifier
    virtual void __fastcall AfterSave() override;
    virtual void __fastcall BeforeSave() override;
    virtual void __fastcall Destroyed() override;
    virtual void __fastcall Modified() override;

    // Toolsapi::INTACustomDockableForm
    virtual System::UnicodeString __fastcall GetCaption() override;
    virtual System::UnicodeString __fastcall GetIdentifier() override;
    virtual Vcl::Forms::TCustomFrameClass __fastcall GetFrameClass() override;
    virtual void __fastcall FrameCreated(Vcl::Forms::TCustomFrame* AFrame) override;
    virtual Vcl::Actnlist::TCustomActionList* __fastcall GetMenuActionList() override;
    virtual Vcl::Imglist::TCustomImageList* __fastcall GetMenuImageList() override;
    virtual void __fastcall CustomizePopupMenu(Vcl::Menus::TPopupMenu* PopupMenu) override;
    virtual Vcl::Actnlist::TCustomActionList* __fastcall GetToolBarActionList() override;
    virtual Vcl::Imglist::TCustomImageList* __fastcall GetToolBarImageList() override;
    virtual void __fastcall CustomizeToolBar(Vcl::Comctrls::TToolBar* ToolBar) override;
    virtual void __fastcall SaveWindowState(System::Inifiles::TCustomIniFile* Desktop,
                                            const System::UnicodeString Section,
                                            bool IsProject) override;
    virtual void __fastcall LoadWindowState(System::Inifiles::TCustomIniFile* Desktop,
                                            const System::UnicodeString Section) override;
    virtual Designintf::TEditState __fastcall GetEditState() override;
    virtual bool __fastcall EditAction(Designintf::TEditAction Action) override;

    // Toolsapi::INTAIDEThemingServicesNotifier
    virtual void __fastcall ChangingTheme() override;
    virtual void __fastcall ChangedTheme() override;
};

//---------------------------------------------------------------------------
#endif
