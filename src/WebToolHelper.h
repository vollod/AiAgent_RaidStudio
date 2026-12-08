//---------------------------------------------------------------------------
#ifndef WebToolHelperH
#define WebToolHelperH
//---------------------------------------------------------------------------
#include <System.Classes.hpp>
#include <atomic>
#include <functional>
#include <memory>
//---------------------------------------------------------------------------

class TWebToolHelper
{
public:
    static System::UnicodeString __fastcall ExecuteListExternalDir(
        const System::UnicodeString& AArgumentsJson);

    static System::UnicodeString __fastcall ExecuteSearchExternalDir(
        const System::UnicodeString& AArgumentsJson);

    static void __fastcall ExecuteFetchUrlAsync(
        const System::UnicodeString& AArgumentsJson,
        const System::UnicodeString& AGitHubToken,
        const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
        const std::shared_ptr<std::atomic<bool>>& AAliveFlag,
        std::function<void(const System::UnicodeString& ResultJson)> AOnDone);

    static void __fastcall ExecuteGitHubBrowseAsync(
        const System::UnicodeString& AArgumentsJson,
        const System::UnicodeString& AGitHubToken,
        const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
        const std::shared_ptr<std::atomic<bool>>& AAliveFlag,
        std::function<void(const System::UnicodeString& ResultJson)> AOnDone);

    static void __fastcall ExecuteSearchWebAsync(
        const System::UnicodeString& AArgumentsJson,
        const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
        const std::shared_ptr<std::atomic<bool>>& AAliveFlag,
        std::function<void(const System::UnicodeString& ResultJson)> AOnDone);
};

//---------------------------------------------------------------------------
#endif
