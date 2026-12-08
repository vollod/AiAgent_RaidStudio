//---------------------------------------------------------------------------
#ifndef CppAgentRegH
#define CppAgentRegH
//---------------------------------------------------------------------------
#include <System.Classes.hpp>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#include <ToolsAPI.hpp>
#pragma clang diagnostic pop
//---------------------------------------------------------------------------

namespace Cppagentreg
{
    void __fastcall PACKAGE Register();
}

extern "C" bool __declspec(dllexport) __stdcall INITWIZARD0001(
    const Toolsapi::_di_IBorlandIDEServices ABorlandIDEServices,
    Toolsapi::TWizardRegisterProc ARegisterProc,
    Toolsapi::TWizardTerminateProc& ATerminate);

//---------------------------------------------------------------------------
#endif
