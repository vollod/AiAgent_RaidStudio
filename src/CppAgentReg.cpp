//---------------------------------------------------------------------------
#pragma hdrstop

#include "CppAgentReg.h"
#include "CppAgentWizard.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#include <ToolsAPI.hpp>
#pragma clang diagnostic pop
#include <atomic>
#include <memory>
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

namespace
{
    static bool g_Initialized = false;
    static TCppAgentWizard* g_WizardObj = nullptr;
    static Toolsapi::_di_IOTAWizard g_WizardIntf = nullptr;
    static std::shared_ptr<std::atomic<bool>> g_AliveFlag;

    void __fastcall WizardTerminate()
    {
        if (g_AliveFlag)
        {
            g_AliveFlag->store(false);
        }

        TCppAgentWizard* wizardObj = g_WizardObj;
        g_WizardObj = nullptr;

        if (wizardObj != nullptr)
        {
            try
            {
                wizardObj->ShutdownIDEBindings();
            }
            catch (...)
            {
            }
        }

        try
        {
            g_WizardIntf = nullptr;
        }
        catch (...)
        {
        }

        g_AliveFlag.reset();
        g_Initialized = false;
    }

    bool __fastcall CreateWizardInstance(
        TCppAgentWizard*& AOutWizardObj,
        Toolsapi::_di_IOTAWizard& AOutWizardIntf)
    {
        AOutWizardObj = nullptr;
        AOutWizardIntf = nullptr;

        TCppAgentWizard* wizardObj = new TCppAgentWizard();
        Toolsapi::_di_IOTAWizard wizardIntf;

        if (wizardObj->QueryInterface(
                __uuidof(Toolsapi::IOTAWizard),
                reinterpret_cast<void**>(&wizardIntf)) != S_OK ||
            !wizardIntf)
        {
            delete wizardObj;
            return false;
        }

        wizardObj->SetOnDestroyedCallback([]() {
            if (g_AliveFlag)
            {
                g_AliveFlag->store(false);
            }
            g_WizardObj = nullptr;
            g_WizardIntf = nullptr;
            g_AliveFlag.reset();
            g_Initialized = false;
        });

        AOutWizardObj = wizardObj;
        AOutWizardIntf = wizardIntf;
        return true;
    }
}
//---------------------------------------------------------------------------

namespace Cppagentreg
{
    void __fastcall PACKAGE Register()
    {
        if (g_Initialized)
        {
            return;
        }

        if (!Toolsapi::BorlandIDEServices)
        {
            return;
        }

        TCppAgentWizard* wizardObj = nullptr;
        Toolsapi::_di_IOTAWizard wizardIntf;
        if (!CreateWizardInstance(wizardObj, wizardIntf))
        {
            return;
        }

        g_Initialized = true;
        g_AliveFlag = std::make_shared<std::atomic<bool>>(true);
        g_WizardObj = wizardObj;

        // В Design-Time .bpl жизненным циклом IOTAWizard управляет сама IDE:
        // при снятии пакета или закрытии RAD Studio среда вызовет Destroyed() и освободит ссылку.
        Toolsapi::RegisterPackageWizard(wizardIntf);

        // Откладываем создание пункта меню Tools и регистрацию DockableForm через ForceQueue,
        // чтобы они гарантированно добавлялись после полной сборки MainForm и MainMenu IDE.
        wizardObj->ScheduleDeferredIDEInit(g_AliveFlag);
    }
}
//---------------------------------------------------------------------------

extern "C" bool __declspec(dllexport) __stdcall INITWIZARD0001(
    const Toolsapi::_di_IBorlandIDEServices ABorlandIDEServices,
    Toolsapi::TWizardRegisterProc ARegisterProc,
    Toolsapi::TWizardTerminateProc& ATerminate)
{
    if (!ABorlandIDEServices && !Toolsapi::BorlandIDEServices)
    {
        return false;
    }

    if (!ARegisterProc)
    {
        return false;
    }

    if (g_Initialized)
    {
        ATerminate = WizardTerminate;
        return true;
    }

    TCppAgentWizard* wizardObj = nullptr;
    Toolsapi::_di_IOTAWizard wizardIntf;
    if (!CreateWizardInstance(wizardObj, wizardIntf))
    {
        return false;
    }

    if (!ARegisterProc(wizardIntf))
    {
        wizardIntf = nullptr;
        return false;
    }

    g_Initialized = true;
    g_AliveFlag = std::make_shared<std::atomic<bool>>(true);
    g_WizardObj = wizardObj;
    g_WizardIntf = wizardIntf;
    ATerminate = WizardTerminate;

    wizardObj->ScheduleDeferredIDEInit(g_AliveFlag);
    return true;
}
//---------------------------------------------------------------------------
