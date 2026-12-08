//---------------------------------------------------------------------------
#pragma hdrstop

#include "CppAgentReg.h"
#include "CppAgentWizard.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#include <ToolsAPI.hpp>
#pragma clang diagnostic pop
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

namespace Cppagentreg
{
    void __fastcall PACKAGE Register()
    {
        TCppAgentWizard* wizardObj = new TCppAgentWizard();
        Toolsapi::_di_IOTAWizard wizardIntf;

        if (wizardObj->QueryInterface(
                __uuidof(Toolsapi::IOTAWizard),
                reinterpret_cast<void**>(&wizardIntf)) == S_OK &&
            wizardIntf)
        {
            Toolsapi::RegisterPackageWizard(wizardIntf);
        }
        else
        {
            delete wizardObj;
        }
    }
}
//---------------------------------------------------------------------------
