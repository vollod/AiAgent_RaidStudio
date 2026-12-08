//---------------------------------------------------------------------------
#pragma hdrstop

#include "AutonomousAgent.h"
#include "EditorHelper.h"
#include "WebToolHelper.h"
#include <System.JSON.hpp>
#include <System.IOUtils.hpp>
#include <System.SysUtils.hpp>
#include <System.Threading.hpp>
#include <Winapi.Windows.hpp>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

namespace
{
    bool __fastcall IsSupportedProjectSourceExt(const System::UnicodeString& AFileName)
    {
        const System::UnicodeString ext =
            System::Sysutils::LowerCase(System::Sysutils::ExtractFileExt(AFileName));
        return ext == L".cpp" || ext == L".c" || ext == L".cc" || ext == L".cxx" ||
               ext == L".h" || ext == L".hpp" || ext == L".hxx" || ext == L".inl" ||
               ext == L".pas" || ext == L".dpr" || ext == L".dpk" || ext == L".inc" ||
               ext == L".lpr" || ext == L".dfm" || ext == L".fmx";
    }

    bool __fastcall IsDelphiProjectFile(const System::UnicodeString& AFileName)
    {
        const System::UnicodeString ext =
            System::Sysutils::LowerCase(System::Sysutils::ExtractFileExt(AFileName));
        return ext == L".dproj" || ext == L".dpr" || ext == L".dpk";
    }

    int __fastcall CountLinesInText(const System::UnicodeString& AText)
    {
        if (AText.IsEmpty())
        {
            return 0;
        }

        int lines = 1;
        const int len = AText.Length();
        for (int i = 1; i <= len; ++i)
        {
            if (AText[i] == L'\n')
            {
                ++lines;
            }
        }
        return lines;
    }

    System::UnicodeString __fastcall NormalizeSlashes(const System::UnicodeString& APath)
    {
        return System::Sysutils::StringReplace(
            APath.Trim(), L"/", L"\\",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
    }

    System::UnicodeString __fastcall MakeRelativeToDir(
        const System::UnicodeString& ABaseDir,
        const System::UnicodeString& AFullPath)
    {
        if (ABaseDir.IsEmpty())
        {
            return AFullPath;
        }

        const System::UnicodeString baseWithSlash =
            System::Sysutils::IncludeTrailingPathDelimiter(ABaseDir);
        if (AFullPath.Length() > baseWithSlash.Length() &&
            System::Sysutils::SameText(
                AFullPath.SubString(1, baseWithSlash.Length()),
                baseWithSlash))
        {
            return AFullPath.SubString(
                baseWithSlash.Length() + 1,
                AFullPath.Length() - baseWithSlash.Length());
        }

        return AFullPath;
    }

    void __fastcall AppendUniqueFile(
        std::vector<System::UnicodeString>& AList,
        const System::UnicodeString& ACandidate)
    {
        const System::UnicodeString trimmed = ACandidate.Trim();
        if (trimmed.IsEmpty() || !IsSupportedProjectSourceExt(trimmed))
        {
            return;
        }

        for (const System::UnicodeString& existing : AList)
        {
            if (System::Sysutils::SameFileName(existing, trimmed))
            {
                return;
            }
        }

        AList.push_back(trimmed);
    }

    System::UnicodeString __fastcall MakeErrorJson(const System::UnicodeString& AMessage)
    {
        std::unique_ptr<System::Json::TJSONObject> obj(new System::Json::TJSONObject());
        obj->AddPair(L"error", AMessage);
        return obj->ToJSON();
    }

    System::UnicodeString __fastcall ExtractJsonStringArg(
        System::Json::TJSONObject* AObj,
        const System::UnicodeString& AKey,
        bool& AOutFound)
    {
        AOutFound = false;
        if (AObj == nullptr)
        {
            return L"";
        }

        System::Json::TJSONValue* val = AObj->GetValue(AKey);
        if (val == nullptr || dynamic_cast<System::Json::TJSONNull*>(val) != nullptr)
        {
            return L"";
        }

        AOutFound = true;
        if (System::Json::TJSONString* strVal = dynamic_cast<System::Json::TJSONString*>(val))
        {
            return strVal->Value();
        }
        return val->Value();
    }

    int __fastcall ExtractJsonIntArg(
        System::Json::TJSONObject* AObj,
        const System::UnicodeString& AKey,
        int AFallback)
    {
        if (AObj == nullptr)
        {
            return AFallback;
        }

        System::Json::TJSONValue* val = AObj->GetValue(AKey);
        if (val == nullptr || dynamic_cast<System::Json::TJSONNull*>(val) != nullptr)
        {
            return AFallback;
        }

        int parsed = AFallback;
        if (System::Sysutils::TryStrToInt(val->Value().Trim(), parsed))
        {
            return parsed;
        }
        return AFallback;
    }

    bool __fastcall ExtractJsonBoolArg(
        System::Json::TJSONObject* AObj,
        const System::UnicodeString& AKey,
        bool AFallback)
    {
        if (AObj == nullptr)
        {
            return AFallback;
        }

        System::Json::TJSONValue* val = AObj->GetValue(AKey);
        if (val == nullptr || dynamic_cast<System::Json::TJSONNull*>(val) != nullptr)
        {
            return AFallback;
        }

        if (System::Json::TJSONBool* boolVal = dynamic_cast<System::Json::TJSONBool*>(val))
        {
            return boolVal->AsBoolean;
        }

        const System::UnicodeString lower = System::Sysutils::LowerCase(val->Value().Trim());
        if (lower == L"true" || lower == L"1") return true;
        if (lower == L"false" || lower == L"0") return false;
        return AFallback;
    }

    System::UnicodeString __fastcall ExtractLineSliceForDiff(
        const System::UnicodeString& AFullText,
        int AStartLine,
        int AEndLine)
    {
        std::unique_ptr<System::Classes::TStringList> allLines(new System::Classes::TStringList());
        allLines->Text = AFullText;
        System::UnicodeString slice;
        for (int ln = AStartLine; ln <= AEndLine && (ln - 1) < allLines->Count; ++ln)
        {
            if (ln > AStartLine)
            {
                slice += L"\r\n";
            }
            slice += allLines->Strings[ln - 1];
        }
        return slice;
    }

    System::UnicodeString __fastcall BuildEditPreviewSnippet(const System::UnicodeString& AContent)
    {
        System::UnicodeString normalized = System::Sysutils::StringReplace(
            AContent, L"\r\n", L"\n",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
        normalized = System::Sysutils::StringReplace(
            normalized, L"\n", L"\r\n",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);

        const int kMaxPreviewChars = 2500;
        if (normalized.Length() > kMaxPreviewChars)
        {
            return normalized.SubString(1, kMaxPreviewChars) +
                   L"\r\n... [truncated preview, total " +
                   System::Sysutils::IntToStr(normalized.Length()) + L" chars]";
        }
        return normalized;
    }

    System::UnicodeString __fastcall BuildAutonomousSystemPrompt(
        const System::UnicodeString& AUserBasePrompt,
        bool AReadOnlyMode,
        bool AEnableWebTools)
    {
        System::UnicodeString base = AUserBasePrompt.Trim();
        if (!base.IsEmpty())
        {
            base += L"\r\n\r\n";
        }

        base +=
            L"You are running inside RAD Studio 13.2 (Win64 IDE, C++Builder & Delphi) as an autonomous coding agent.\r\n"
            L"You have local IDE tools:\r\n"
            L"- get_project_files: inspect all C++ (.cpp/.h/.hpp), Delphi (.pas/.dpr/.dpk/.inc), and read-only form (.dfm/.fmx) files in the active project, plus project_type.\r\n"
            L"- search_in_files: grep symbols, classes, #include/uses, or text across all active project files (returns file:line).\r\n"
            L"- read_file: read UTF-8/ANSI source, read-only .dfm/.fmx form text, or any local file by full path (optionally pass start_line and end_line).\r\n"
            L"- list_external_dir: inspect directories outside the active project (legacy Delphi sources, cloned GitHub repos, third-party SDKs, RAD Studio headers).\r\n"
            L"- search_external_dir: grep symbols, types, procedures, or UI events across an external folder on disk (ideal when porting an old Delphi codebase into the active C++Builder project).\r\n";

        if (AEnableWebTools)
        {
            base +=
                L"- github_browse: browse or search a GitHub repository by URL or owner/repo and read files from it.\r\n"
                L"- fetch_url: read any public webpage, documentation, or raw source URL (HTML is cleaned to text).\r\n"
                L"- search_web: search the web for docs, examples, or GitHub repositories.\r\n";
        }

        if (!AReadOnlyMode)
        {
            base +=
                L"- patch_file: PREFERRED for edits — replace ONLY lines start_line..end_line (1-based) via undoable IOTAEditWriter.\r\n"
                L"- edit_file: replace an entire small file (<120 lines) via undoable IOTAEditWriter.\r\n";
        }

        base +=
            L"- compile_project: compile the active C++Builder or Delphi project and inspect compiler/linker diagnostics.\r\n\r\n"
            L"Rules:\r\n"
            L"1. Use search_in_files / get_project_files / search_external_dir / read_file before making conclusions or edits.\r\n"
            L"2. .dfm and .fmx form files are strictly READ-ONLY (never try to edit or patch .dfm/.fmx files).\r\n";

        if (AReadOnlyMode)
        {
            base +=
                L"3. READ-ONLY MODE IS ENABLED: analyze, search, read, browse web/GitHub, and compile only; suggest code changes as text without calling edit tools.\r\n";
        }
        else
        {
            base +=
                L"3. ALWAYS prefer patch_file(path, start_line, end_line, content) for targeted edits; NEVER rewrite a large file (>120 lines) with edit_file.\r\n";
        }

        base +=
            L"4. When migrating Delphi units/forms into C++Builder, inspect the Delphi .pas/.dpr/.dfm/.fmx files first, preserve exact component names and event signatures from .dfm/.fmx, and produce clean modern C++17 (bcc64) code. When editing an active Delphi project (.dproj), write clean Object Pascal.\r\n"
            L"5. If compile_project fails due to a missing third-party header or unit (e.g. 'dxColorPicker.hpp' or 'F1026 File not found'), explain the missing dependency and ask the user before deleting components or rewriting large files.\r\n"
            L"6. If edit_file / patch_file returns status 'rejected', respect the user's decision and adapt or ask how to proceed.\r\n"
            L"7. NEVER announce what tool you will use and stop. Invoke tools immediately (via tool_calls or <tool_call>{\"name\":\"...\",\"arguments\":{...}}</tool_call>).\r\n"
            L"8. Only stop calling tools and give a final summary once the task is actually finished and verified.";

        return base;
    }
}
//---------------------------------------------------------------------------

TPendingFileEdit::TPendingFileEdit()
    : StartLine(0)
    , EndLine(0)
    , OldLineCount(0)
    , NewLineCount(0)
{
}
//---------------------------------------------------------------------------

Toolsapi::_di_IOTAProject __fastcall TProjectToolExecutor::GetActiveProject()
{
    if (Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAModuleServices moduleServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAModuleServices),
                reinterpret_cast<void**>(&moduleServices)) == S_OK &&
            moduleServices)
        {
            if (Toolsapi::_di_IOTAProject proj = moduleServices->GetActiveProject())
            {
                return proj;
            }
        }
    }

    return Toolsapi::GetActiveProject();
}
//---------------------------------------------------------------------------

std::vector<System::UnicodeString> __fastcall TProjectToolExecutor::GetProjectFilesList(
    const Toolsapi::_di_IOTAProject& AProject,
    bool AIncludeFullPaths)
{
    std::vector<System::UnicodeString> files;
    if (!AProject)
    {
        return files;
    }

    std::unique_ptr<System::Classes::TStringList> completeList(new System::Classes::TStringList());
    AProject->GetCompleteFileList(completeList.get());
    for (int i = 0; i < completeList->Count; ++i)
    {
        AppendUniqueFile(files, completeList->Strings[i]);
    }

    const int modCount = AProject->GetModuleCount();
    for (int i = 0; i < modCount; ++i)
    {
        if (Toolsapi::_di_IOTAModuleInfo modInfo = AProject->GetModule(i))
        {
            AppendUniqueFile(files, modInfo->GetFileName());

            std::unique_ptr<System::Classes::TStringList> extraFiles(new System::Classes::TStringList());
            modInfo->GetAdditionalFiles(extraFiles.get());
            for (int j = 0; j < extraFiles->Count; ++j)
            {
                AppendUniqueFile(files, extraFiles->Strings[j]);
            }
        }
    }

    if (!AIncludeFullPaths)
    {
        const System::UnicodeString projectDir =
            System::Sysutils::ExtractFilePath(AProject->GetFileName());
        for (System::UnicodeString& path : files)
        {
            path = MakeRelativeToDir(projectDir, path);
        }
    }

    return files;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TProjectToolExecutor::ResolveProjectFilePath(
    const Toolsapi::_di_IOTAProject& AProject,
    const System::UnicodeString& ARequestedPath)
{
    const System::UnicodeString normalized = NormalizeSlashes(ARequestedPath);
    if (normalized.IsEmpty())
    {
        return L"";
    }

    if (System::Ioutils::TPath::IsPathRooted(normalized))
    {
        return normalized;
    }

    if (AProject)
    {
        const System::UnicodeString projectDir =
            System::Sysutils::ExtractFilePath(AProject->GetFileName());
        if (!projectDir.IsEmpty())
        {
            const System::UnicodeString combined =
                System::Ioutils::TPath::GetFullPath(
                    System::Ioutils::TPath::Combine(projectDir, normalized));
            if (System::Sysutils::FileExists(combined) ||
                TEditorHelper::GetSourceEditorForFile(combined))
            {
                return combined;
            }
        }

        const std::vector<System::UnicodeString> projectFiles = GetProjectFilesList(AProject, true);
        const System::UnicodeString suffixSlash = L"\\" + normalized;
        for (const System::UnicodeString& fullPath : projectFiles)
        {
            if (System::Sysutils::SameFileName(fullPath, normalized) ||
                System::Sysutils::SameFileName(
                    System::Sysutils::ExtractFileName(fullPath),
                    normalized))
            {
                return fullPath;
            }

            if (fullPath.Length() >= suffixSlash.Length())
            {
                const System::UnicodeString tail = fullPath.SubString(
                    fullPath.Length() - suffixSlash.Length() + 1,
                    suffixSlash.Length());
                if (System::Sysutils::SameText(tail, suffixSlash))
                {
                    return fullPath;
                }
            }
        }

        if (!projectDir.IsEmpty())
        {
            return System::Ioutils::TPath::GetFullPath(
                System::Ioutils::TPath::Combine(projectDir, normalized));
        }
    }

    return normalized;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TProjectToolExecutor::ExecuteGetProjectFiles()
{
    Toolsapi::_di_IOTAProject project = GetActiveProject();
    if (!project)
    {
        return MakeErrorJson(L"No active project is currently open in RAD Studio IDE.");
    }

    const System::UnicodeString projectFile = project->GetFileName();
    const System::UnicodeString projectDir = System::Sysutils::ExtractFilePath(projectFile);
    const std::vector<System::UnicodeString> fullFiles = GetProjectFilesList(project, true);

    std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
    root->AddPair(L"project", projectFile);
    root->AddPair(
        L"project_type",
        System::UnicodeString(IsDelphiProjectFile(projectFile) ? L"delphi" : L"cppbuilder"));
    root->AddPair(L"configuration", project->GetConfiguration());
    root->AddPair(L"platform", project->GetPlatform());
    root->AddPair(L"file_count", new System::Json::TJSONNumber(static_cast<int>(fullFiles.size())));

    System::Json::TJSONArray* arr = new System::Json::TJSONArray();
    for (const System::UnicodeString& fullPath : fullFiles)
    {
        arr->Add(MakeRelativeToDir(projectDir, fullPath));
    }
    root->AddPair(L"files", arr);

    return root->ToJSON();
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TProjectToolExecutor::ExecuteSearchInFiles(
    const System::UnicodeString& AArgumentsJson)
{
    Toolsapi::_di_IOTAProject project = GetActiveProject();
    if (!project)
    {
        return MakeErrorJson(L"No active project is currently open in RAD Studio IDE.");
    }

    std::unique_ptr<System::Json::TJSONValue> argVal(
        System::Json::TJSONObject::ParseJSONValue(AArgumentsJson));
    System::Json::TJSONObject* argObj =
        dynamic_cast<System::Json::TJSONObject*>(argVal.get());

    bool hasQuery = false;
    System::UnicodeString query = ExtractJsonStringArg(argObj, L"query", hasQuery);
    if (!hasQuery || query.Trim().IsEmpty())
    {
        query = ExtractJsonStringArg(argObj, L"pattern", hasQuery);
    }
    if (!hasQuery || query.Trim().IsEmpty())
    {
        query = ExtractJsonStringArg(argObj, L"text", hasQuery);
    }
    query = query.Trim();
    if (query.IsEmpty())
    {
        return MakeErrorJson(L"Missing required argument 'query'.");
    }

    const bool caseSensitive = ExtractJsonBoolArg(argObj, L"case_sensitive", false);
    bool hasFilter = false;
    const System::UnicodeString fileFilter =
        System::Sysutils::LowerCase(ExtractJsonStringArg(argObj, L"file_filter", hasFilter).Trim());
    const int maxResults =
        std::max(1, std::min(100, ExtractJsonIntArg(argObj, L"max_results", 40)));

    const System::UnicodeString searchKey =
        caseSensitive ? query : System::Sysutils::LowerCase(query);
    const std::wstring searchW(searchKey.c_str(), static_cast<size_t>(searchKey.Length()));

    const System::UnicodeString projectDir =
        System::Sysutils::ExtractFilePath(project->GetFileName());
    const std::vector<System::UnicodeString> projectFiles = GetProjectFilesList(project, true);

    std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
    root->AddPair(L"query", query);
    root->AddPair(L"case_sensitive", new System::Json::TJSONBool(caseSensitive));

    System::Json::TJSONArray* matchesArr = new System::Json::TJSONArray();
    int matchCount = 0;
    int filesScanned = 0;
    bool truncated = false;

    for (const System::UnicodeString& fullPath : projectFiles)
    {
        const System::UnicodeString relPath = MakeRelativeToDir(projectDir, fullPath);
        if (!fileFilter.IsEmpty())
        {
            const System::UnicodeString lowerRel = System::Sysutils::LowerCase(relPath);
            if (lowerRel.Pos(fileFilter) <= 0)
            {
                continue;
            }
        }

        System::UnicodeString content;
        bool fromOpenBuffer = false;
        if (!TEditorHelper::ReadFileOrBuffer(fullPath, content, fromOpenBuffer))
        {
            continue;
        }
        ++filesScanned;

        std::unique_ptr<System::Classes::TStringList> lines(new System::Classes::TStringList());
        lines->Text = content;
        for (int i = 0; i < lines->Count; ++i)
        {
            const System::UnicodeString rawLine = lines->Strings[i];
            const System::UnicodeString hay =
                caseSensitive ? rawLine : System::Sysutils::LowerCase(rawLine);
            const std::wstring hayW(hay.c_str(), static_cast<size_t>(hay.Length()));

            if (hayW.find(searchW) != std::wstring::npos)
            {
                if (matchCount >= maxResults)
                {
                    truncated = true;
                    break;
                }

                System::UnicodeString snippet = rawLine.Trim();
                if (snippet.Length() > 220)
                {
                    snippet = snippet.SubString(1, 220) + L"...";
                }

                System::Json::TJSONObject* mObj = new System::Json::TJSONObject();
                mObj->AddPair(L"file", relPath);
                mObj->AddPair(L"line", new System::Json::TJSONNumber(i + 1));
                mObj->AddPair(L"text", snippet);
                matchesArr->AddElement(mObj);
                ++matchCount;
            }
        }

        if (truncated)
        {
            break;
        }
    }

    root->AddPair(L"files_scanned", new System::Json::TJSONNumber(filesScanned));
    root->AddPair(L"match_count", new System::Json::TJSONNumber(matchCount));
    root->AddPair(L"truncated", new System::Json::TJSONBool(truncated));
    root->AddPair(L"matches", matchesArr);
    return root->ToJSON();
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TProjectToolExecutor::ExecuteReadFile(
    const System::UnicodeString& AArgumentsJson)
{
    std::unique_ptr<System::Json::TJSONValue> argVal(
        System::Json::TJSONObject::ParseJSONValue(AArgumentsJson));
    System::Json::TJSONObject* argObj =
        dynamic_cast<System::Json::TJSONObject*>(argVal.get());

    bool hasPath = false;
    System::UnicodeString reqPath = ExtractJsonStringArg(argObj, L"path", hasPath).Trim();
    if (!hasPath || reqPath.IsEmpty())
    {
        reqPath = ExtractJsonStringArg(argObj, L"file_path", hasPath).Trim();
    }
    if (!hasPath || reqPath.IsEmpty())
    {
        reqPath = ExtractJsonStringArg(argObj, L"filename", hasPath).Trim();
    }
    if (!hasPath || reqPath.IsEmpty())
    {
        return MakeErrorJson(L"Missing required argument 'path'.");
    }

    Toolsapi::_di_IOTAProject project = GetActiveProject();
    const System::UnicodeString resolvedPath = ResolveProjectFilePath(project, reqPath);

    System::UnicodeString content;
    bool fromOpenBuffer = false;
    if (!TEditorHelper::ReadFileOrBuffer(resolvedPath, content, fromOpenBuffer))
    {
        return MakeErrorJson(L"File not found or unreadable: " + resolvedPath);
    }

    const int totalLines = CountLinesInText(content);
    const int reqStart = ExtractJsonIntArg(argObj, L"start_line", 0);
    const int reqEnd = ExtractJsonIntArg(argObj, L"end_line", 0);

    System::UnicodeString outputContent = content;
    int returnedStart = 1;
    int returnedEnd = totalLines;

    if (reqStart > 0)
    {
        const int maxLines = std::max(1, totalLines);
        returnedStart = std::max(1, std::min(reqStart, maxLines));
        returnedEnd = (reqEnd >= returnedStart)
            ? std::min(reqEnd, maxLines)
            : std::min(maxLines, returnedStart + 119);

        std::unique_ptr<System::Classes::TStringList> allLines(new System::Classes::TStringList());
        allLines->Text = content;
        System::UnicodeString slice;
        for (int ln = returnedStart; ln <= returnedEnd && (ln - 1) < allLines->Count; ++ln)
        {
            if (!slice.IsEmpty())
            {
                slice += L"\r\n";
            }
            slice += allLines->Strings[ln - 1];
        }
        outputContent = slice;
    }

    bool truncated = false;
    const int kMaxChars = 60000;
    if (outputContent.Length() > kMaxChars)
    {
        outputContent = outputContent.SubString(1, kMaxChars) + L"\r\n... [truncated at 60000 chars]";
        truncated = true;
    }

    std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
    root->AddPair(L"path", resolvedPath);
    root->AddPair(L"from_unsaved_open_buffer", new System::Json::TJSONBool(fromOpenBuffer));
    root->AddPair(L"read_only", new System::Json::TJSONBool(TEditorHelper::IsDfmFilePath(resolvedPath)));
    root->AddPair(L"line_count", new System::Json::TJSONNumber(totalLines));
    root->AddPair(L"start_line", new System::Json::TJSONNumber(returnedStart));
    root->AddPair(L"end_line", new System::Json::TJSONNumber(returnedEnd));
    root->AddPair(L"truncated", new System::Json::TJSONBool(truncated));
    root->AddPair(L"content", outputContent);

    return root->ToJSON();
}
//---------------------------------------------------------------------------

bool __fastcall TProjectToolExecutor::PreparePatchFile(
    const System::UnicodeString& AArgumentsJson,
    bool AReadOnlyMode,
    TPendingFileEdit& AOutPending,
    System::UnicodeString& AOutErrorJson)
{
    AOutErrorJson = L"";
    if (AReadOnlyMode)
    {
        AOutErrorJson = MakeErrorJson(
            L"Read-Only mode is enabled; file modifications are blocked.");
        return false;
    }

    std::unique_ptr<System::Json::TJSONValue> argVal(
        System::Json::TJSONObject::ParseJSONValue(AArgumentsJson));
    System::Json::TJSONObject* argObj =
        dynamic_cast<System::Json::TJSONObject*>(argVal.get());
    if (argObj == nullptr)
    {
        AOutErrorJson = MakeErrorJson(L"Invalid JSON arguments for patch_file.");
        return false;
    }

    bool hasPath = false;
    bool hasContent = false;
    System::UnicodeString reqPath = ExtractJsonStringArg(argObj, L"path", hasPath).Trim();
    if (!hasPath || reqPath.IsEmpty())
    {
        reqPath = ExtractJsonStringArg(argObj, L"file_path", hasPath).Trim();
    }
    if (!hasPath || reqPath.IsEmpty())
    {
        reqPath = ExtractJsonStringArg(argObj, L"filename", hasPath).Trim();
    }
    const int startLine = ExtractJsonIntArg(argObj, L"start_line", 0);
    const int endLine = ExtractJsonIntArg(argObj, L"end_line", 0);
    const System::UnicodeString newContent = ExtractJsonStringArg(argObj, L"content", hasContent);

    if (!hasPath || reqPath.IsEmpty())
    {
        AOutErrorJson = MakeErrorJson(L"Missing required argument 'path'.");
        return false;
    }
    if (startLine <= 0 || endLine < startLine)
    {
        AOutErrorJson = MakeErrorJson(L"Invalid 'start_line'/'end_line' range for patch_file.");
        return false;
    }
    if (!hasContent)
    {
        AOutErrorJson = MakeErrorJson(L"Missing required argument 'content'.");
        return false;
    }

    Toolsapi::_di_IOTAProject project = GetActiveProject();
    const System::UnicodeString resolvedPath = ResolveProjectFilePath(project, reqPath);
    if (TEditorHelper::IsDfmFilePath(resolvedPath))
    {
        AOutErrorJson = MakeErrorJson(
            L"Modifying .dfm/.fmx form files is blocked for safety (forms are read-only): " + resolvedPath);
        return false;
    }

    System::UnicodeString existingContent;
    bool fromOpenBuffer = false;
    if (!TEditorHelper::ReadFileOrBuffer(resolvedPath, existingContent, fromOpenBuffer))
    {
        AOutErrorJson = MakeErrorJson(
            L"Target file does not exist in project or disk: " + resolvedPath);
        return false;
    }

    const int totalLines = std::max(1, CountLinesInText(existingContent));
    const int clampedStart = std::max(1, std::min(startLine, totalLines));
    const int clampedEnd = std::max(clampedStart, std::min(endLine, totalLines));
    const System::UnicodeString oldSlice =
        ExtractLineSliceForDiff(existingContent, clampedStart, clampedEnd);

    AOutPending.FilePath = resolvedPath;
    AOutPending.NewContent = newContent;
    AOutPending.DiffPreview = TEditorHelper::BuildLineDiff(oldSlice, newContent, clampedStart, 120);
    AOutPending.StartLine = clampedStart;
    AOutPending.EndLine = clampedEnd;
    AOutPending.OldLineCount = (clampedEnd - clampedStart + 1);
    AOutPending.NewLineCount = CountLinesInText(newContent);
    return true;
}
//---------------------------------------------------------------------------

bool __fastcall TProjectToolExecutor::PrepareEditFile(
    const System::UnicodeString& AArgumentsJson,
    bool AReadOnlyMode,
    TPendingFileEdit& AOutPending,
    System::UnicodeString& AOutErrorJson)
{
    AOutErrorJson = L"";
    if (AReadOnlyMode)
    {
        AOutErrorJson = MakeErrorJson(
            L"Read-Only mode is enabled; file modifications are blocked.");
        return false;
    }

    std::unique_ptr<System::Json::TJSONValue> argVal(
        System::Json::TJSONObject::ParseJSONValue(AArgumentsJson));
    System::Json::TJSONObject* argObj =
        dynamic_cast<System::Json::TJSONObject*>(argVal.get());
    if (argObj == nullptr)
    {
        AOutErrorJson = MakeErrorJson(L"Invalid JSON arguments for edit_file.");
        return false;
    }

    bool hasPath = false;
    bool hasContent = false;
    System::UnicodeString reqPath = ExtractJsonStringArg(argObj, L"path", hasPath).Trim();
    if (!hasPath || reqPath.IsEmpty())
    {
        reqPath = ExtractJsonStringArg(argObj, L"file_path", hasPath).Trim();
    }
    if (!hasPath || reqPath.IsEmpty())
    {
        reqPath = ExtractJsonStringArg(argObj, L"filename", hasPath).Trim();
    }
    const System::UnicodeString newContent = ExtractJsonStringArg(argObj, L"content", hasContent);

    if (!hasPath || reqPath.IsEmpty())
    {
        AOutErrorJson = MakeErrorJson(L"Missing required argument 'path'.");
        return false;
    }
    if (!hasContent)
    {
        AOutErrorJson = MakeErrorJson(L"Missing required argument 'content'.");
        return false;
    }

    Toolsapi::_di_IOTAProject project = GetActiveProject();
    const System::UnicodeString resolvedPath = ResolveProjectFilePath(project, reqPath);
    if (TEditorHelper::IsDfmFilePath(resolvedPath))
    {
        AOutErrorJson = MakeErrorJson(
            L"Modifying .dfm/.fmx form files is blocked for safety (forms are read-only): " + resolvedPath);
        return false;
    }

    System::UnicodeString existingContent;
    bool fromOpenBuffer = false;
    if (!TEditorHelper::ReadFileOrBuffer(resolvedPath, existingContent, fromOpenBuffer))
    {
        AOutErrorJson = MakeErrorJson(
            L"Target file does not exist in project or disk: " + resolvedPath);
        return false;
    }

    AOutPending.FilePath = resolvedPath;
    AOutPending.NewContent = newContent;
    AOutPending.DiffPreview = TEditorHelper::BuildLineDiff(existingContent, newContent, 1, 120);
    AOutPending.StartLine = 0;
    AOutPending.EndLine = 0;
    AOutPending.OldLineCount = CountLinesInText(existingContent);
    AOutPending.NewLineCount = CountLinesInText(newContent);
    return true;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TProjectToolExecutor::ApplyPreparedEdit(
    const TPendingFileEdit& APending)
{
    System::UnicodeString errorText;
    const bool isPatch = (APending.StartLine > 0 && APending.EndLine >= APending.StartLine);
    const bool applied = isPatch
        ? TEditorHelper::ReplaceLineRange(
              APending.FilePath, APending.StartLine, APending.EndLine, APending.NewContent, errorText)
        : TEditorHelper::ReplaceEntireBuffer(APending.FilePath, APending.NewContent, errorText);

    if (!applied)
    {
        return MakeErrorJson(errorText);
    }

    std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
    root->AddPair(L"status", System::UnicodeString(L"applied"));
    root->AddPair(L"path", APending.FilePath);
    if (isPatch)
    {
        root->AddPair(L"start_line", new System::Json::TJSONNumber(APending.StartLine));
        root->AddPair(L"end_line", new System::Json::TJSONNumber(APending.EndLine));
    }
    root->AddPair(L"line_count", new System::Json::TJSONNumber(APending.NewLineCount));
    root->AddPair(L"undo_supported", new System::Json::TJSONBool(true));
    return root->ToJSON();
}
//---------------------------------------------------------------------------

void __fastcall TProjectToolExecutor::ExecuteCompileProjectAsync(
    const std::shared_ptr<std::atomic<bool>>& ACancelFlag,
    const std::shared_ptr<std::atomic<bool>>& AAliveFlag,
    const std::shared_ptr<TCompilerErrorFixer>& AErrorFixer,
    std::function<void(const System::UnicodeString& ResultJson)> AOnDone)
{
    Toolsapi::_di_IOTAProject project = GetActiveProject();
    if (!project)
    {
        if (AOnDone)
        {
            AOnDone(MakeErrorJson(L"No active project is currently open in RAD Studio IDE."));
        }
        return;
    }

    if (Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAModuleServices moduleServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAModuleServices),
                reinterpret_cast<void**>(&moduleServices)) == S_OK &&
            moduleServices)
        {
            moduleServices->SaveAll();
        }
    }

    const System::UnicodeString projectPath = project->GetFileName();
    const System::UnicodeString projectDir = System::Sysutils::ExtractFileDir(projectPath);
    const System::UnicodeString configName = project->GetConfiguration();
    const System::UnicodeString platformName = project->GetPlatform();

    std::shared_ptr<std::atomic<bool>> cancelFlag = ACancelFlag;
    std::shared_ptr<std::atomic<bool>> aliveFlag = AAliveFlag;
    std::shared_ptr<TCompilerErrorFixer> errorFixer = AErrorFixer;

    // Сначала запускаем неблокирующую асинхронную сборку через MSBuild (без модального диалога IDE),
    // и лишь если rsvars.bat/msbuild недоступен — используем IOTAProjectBuilder как fallback.
    System::Threading::TTask::Run(
        [projectPath, projectDir, configName, platformName,
         cancelFlag, aliveFlag, errorFixer, AOnDone]() {
            bool msbuildRan = false;
            int msbuildExitCode = 1;
            System::UnicodeString compilerOutput = TCompilerErrorFixer::RunMsBuildDiagnosticCapture(
                projectPath,
                configName,
                platformName,
                cancelFlag,
                msbuildRan,
                msbuildExitCode);

            if (cancelFlag && cancelFlag->load())
            {
                return;
            }

            System::Classes::TThread::Queue(
                nullptr,
                [projectPath, projectDir, configName, platformName,
                 msbuildRan, msbuildExitCode, compilerOutput,
                 aliveFlag, cancelFlag, errorFixer, AOnDone]() {
                    if (aliveFlag && !aliveFlag->load()) return;
                    if (cancelFlag && cancelFlag->load()) return;

                    bool buildOk = msbuildRan ? (msbuildExitCode == 0) : false;
                    System::UnicodeString finalOutput = compilerOutput;

                    if (!msbuildRan)
                    {
                        if (Toolsapi::_di_IOTAProject activeProj = GetActiveProject())
                        {
                            if (Toolsapi::_di_IOTAProjectBuilder builder = activeProj->GetProjectBuilder())
                            {
                                if (errorFixer)
                                {
                                    errorFixer->BeginExternalCompile();
                                }
                                buildOk = builder->BuildProject(
                                    Toolsapi::TOTACompileMode::cmOTAMake, true, true);
                                if (errorFixer)
                                {
                                    errorFixer->EndExternalCompile();
                                }
                            }
                        }
                    }

                    const std::vector<TCompilerDiagnostic> moduleDiagnostics =
                        TCompilerErrorFixer::CollectModuleErrors();

                    std::vector<TCompilerDiagnostic> parsedDiags;
                    if (!finalOutput.IsEmpty())
                    {
                        parsedDiags = TCompilerErrorFixer::ParseDiagnosticsFromText(
                            finalOutput, projectDir);
                    }
                    std::vector<TCompilerDiagnostic> mergedDiags =
                        TCompilerErrorFixer::MergeDiagnostics(parsedDiags, moduleDiagnostics);

                    if (!buildOk && mergedDiags.empty() && !finalOutput.Trim().IsEmpty())
                    {
                        TCompilerDiagnostic fallbackDiag;
                        fallbackDiag.Severity = TDiagnosticSeverity::Error;
                        fallbackDiag.Tool = msbuildRan ? L"msbuild" : L"compiler";
                        fallbackDiag.Message = finalOutput.Trim().SubString(1, 500);
                        fallbackDiag.RawLine = fallbackDiag.Message;
                        mergedDiags.push_back(fallbackDiag);
                    }

                    if (errorFixer)
                    {
                        errorFixer->SetDiagnostics(mergedDiags);
                    }

                    std::unique_ptr<System::Json::TJSONObject> root(new System::Json::TJSONObject());
                    root->AddPair(L"success", new System::Json::TJSONBool(buildOk));
                    root->AddPair(L"project", projectPath);
                    root->AddPair(L"configuration", configName);
                    root->AddPair(L"platform", platformName);
                    root->AddPair(L"msbuild_used", new System::Json::TJSONBool(msbuildRan));

                    System::Json::TJSONArray* diagArr = new System::Json::TJSONArray();
                    for (const TCompilerDiagnostic& item : mergedDiags)
                    {
                        System::Json::TJSONObject* dObj = new System::Json::TJSONObject();
                        dObj->AddPair(L"severity", TCompilerErrorFixer::SeverityToString(item.Severity));
                        dObj->AddPair(L"tool", item.Tool);
                        dObj->AddPair(L"file", item.FilePath);
                        dObj->AddPair(L"line", new System::Json::TJSONNumber(item.Line));
                        dObj->AddPair(L"column", new System::Json::TJSONNumber(item.Column));
                        dObj->AddPair(L"message", item.Message);
                        diagArr->AddElement(dObj);
                    }
                    root->AddPair(L"structured_diagnostics", diagArr);

                    if (msbuildRan)
                    {
                        root->AddPair(L"msbuild_exit_code", new System::Json::TJSONNumber(msbuildExitCode));
                    }
                    if (!finalOutput.IsEmpty())
                    {
                        root->AddPair(L"compiler_output", finalOutput);
                    }
                    else if (buildOk)
                    {
                        root->AddPair(
                            L"message",
                            System::UnicodeString(L"Build succeeded cleanly."));
                    }

                    if (AOnDone)
                    {
                        AOnDone(root->ToJSON());
                    }
                });
        });
}
//---------------------------------------------------------------------------

TAutonomousAgent::TAutonomousAgent()
    : FLLMClient(new TAgentLLMClient())
    , FAliveFlag(std::make_shared<std::atomic<bool>>(true))
    , FPendingToolIndex(0)
    , FHasPendingEdit(false)
    , FIsRunning(false)
    , FCurrentStep(0)
    , FMaxSteps(kDefaultMaxSteps)
    , FCurrentReasoningChars(0)
    , FLastReasoningUiTick(0)
{
}
//---------------------------------------------------------------------------

TAutonomousAgent::~TAutonomousAgent()
{
    if (FAliveFlag)
    {
        FAliveFlag->store(false);
    }
    Cancel();
}
//---------------------------------------------------------------------------

void __fastcall TAutonomousAgent::SetErrorFixer(const std::shared_ptr<TCompilerErrorFixer>& AErrorFixer)
{
    FErrorFixer = AErrorFixer;
}
//---------------------------------------------------------------------------

bool __fastcall TAutonomousAgent::IsRunning() const
{
    return FIsRunning;
}
//---------------------------------------------------------------------------

bool __fastcall TAutonomousAgent::HasPendingEdit() const
{
    return FHasPendingEdit;
}
//---------------------------------------------------------------------------

int __fastcall TAutonomousAgent::GetCurrentStep() const
{
    return FCurrentStep;
}
//---------------------------------------------------------------------------

int __fastcall TAutonomousAgent::GetMaxSteps() const
{
    return FMaxSteps;
}
//---------------------------------------------------------------------------

const System::UnicodeString& __fastcall TAutonomousAgent::GetFinalAssistantReply() const
{
    return FFinalAssistantReply;
}
//---------------------------------------------------------------------------

void __fastcall TAutonomousAgent::StartTask(
    const TAgentSettings& ASettings,
    const std::vector<TLLMMessage>& AContextMessages,
    const System::UnicodeString& AUserPrompt,
    const TAgentCallbacks& ACallbacks,
    int AMaxSteps)
{
    Cancel();

    FSettings = ASettings;
    FCallbacks = ACallbacks;
    FMaxSteps = (AMaxSteps >= 1) ? AMaxSteps : kDefaultMaxSteps;
    FCurrentStep = 0;
    FIsRunning = true;
    FHasPendingEdit = false;
    FPendingToolCalls.clear();
    FPendingToolIndex = 0;
    FFinalAssistantReply = L"";

    FCancelToken = TLLMCancelToken::Create();

    FHistory.clear();
    TLLMMessage sysMsg;
    sysMsg.Role = L"system";
    sysMsg.Content = BuildAutonomousSystemPrompt(
        ASettings.SystemPrompt, ASettings.ReadOnlyMode, ASettings.EnableWebTools);
    FHistory.push_back(sysMsg);

    for (const TLLMMessage& msg : AContextMessages)
    {
        if (msg.Role != L"system")
        {
            FHistory.push_back(msg);
        }
    }

    TLLMMessage userMsg;
    userMsg.Role = L"user";
    userMsg.Content = AUserPrompt;
    FHistory.push_back(userMsg);

    RunNextStep();
}
//---------------------------------------------------------------------------

void __fastcall TAutonomousAgent::Cancel()
{
    FCancelToken.Cancel();
    if (FLLMClient)
    {
        FLLMClient->CancelActive();
    }

    if (FIsRunning)
    {
        const bool wasPending = FHasPendingEdit;
        FHasPendingEdit = false;
        FPendingToolCalls.clear();
        FPendingToolIndex = 0;
        if (wasPending)
        {
            FinishAgent(false, true, L"Autonomous agent cancelled while awaiting edit confirmation.");
        }
    }
}
//---------------------------------------------------------------------------

void __fastcall TAutonomousAgent::MaybeCompactHistory()
{
    if (!FSettings.AutoCompactHistory || FHistory.size() <= 6)
    {
        return;
    }

    const int limit = std::max(4096, FSettings.ContextLimitTokens);
    const int threshold = (limit * 3) / 4;
    const int estTokens = TAgentLLMClient::EstimateMessagesTokens(FHistory);
    if (estTokens <= threshold)
    {
        return;
    }

    // Сохраняем system[0] и исходное задание user[1], а середину сжимаем в краткую сводку
    size_t headKeep = 1;
    if (FHistory.size() > 1 && FHistory[1].Role == L"user")
    {
        headKeep = 2;
    }

    size_t tailStart = (FHistory.size() > 4) ? (FHistory.size() - 4) : headKeep;
    // Не разрываем пару assistant(tool_calls) -> tool
    while (tailStart < FHistory.size() && FHistory[tailStart].Role == L"tool")
    {
        ++tailStart;
    }

    if (tailStart <= headKeep + 1)
    {
        return;
    }

    std::vector<TLLMMessage> compacted;
    for (size_t i = 0; i < headKeep; ++i)
    {
        compacted.push_back(FHistory[i]);
    }

    System::UnicodeString digest =
        L"[Compacted context: omitted " +
        System::Sysutils::IntToStr(static_cast<int>(tailStart - headKeep)) +
        L" intermediate messages to stay within " + System::Sysutils::IntToStr(limit) +
        L" token budget]\r\nSummary of earlier steps:";

    int addedItems = 0;
    for (size_t i = headKeep; i < tailStart && addedItems < 10; ++i)
    {
        const TLLMMessage& m = FHistory[i];
        System::UnicodeString line;
        if (m.Role == L"assistant" && !m.ToolCalls.empty())
        {
            line = L"- assistant called " + m.ToolCalls[0].FunctionName;
        }
        else if (m.Role == L"tool")
        {
            line = L"- tool(" + m.Name + L"): " + m.Content.Trim().SubString(1, 160);
        }
        else
        {
            line = L"- " + m.Role + L": " + m.Content.Trim().SubString(1, 160);
        }
        digest += L"\r\n" + line;
        ++addedItems;
    }

    TLLMMessage summaryMsg;
    summaryMsg.Role = L"assistant";
    summaryMsg.Content = digest;
    compacted.push_back(summaryMsg);

    for (size_t i = tailStart; i < FHistory.size(); ++i)
    {
        compacted.push_back(FHistory[i]);
    }

    FHistory.swap(compacted);
    const int newTokens = TAgentLLMClient::EstimateMessagesTokens(FHistory);
    if (FCallbacks.OnLog)
    {
        FCallbacks.OnLog(
            L"[Context] Auto-compacted agent history: ~" +
            System::Sysutils::IntToStr(estTokens) + L" -> ~" +
            System::Sysutils::IntToStr(newTokens) + L" tokens.");
    }
}
//---------------------------------------------------------------------------

void __fastcall TAutonomousAgent::RunNextStep()
{
    if (!FIsRunning || FCancelToken.IsCancelled())
    {
        FinishAgent(false, true, L"Autonomous agent cancelled.");
        return;
    }

    if (FCurrentStep >= FMaxSteps)
    {
        FinishAgent(
            true,
            false,
            L"Reached maximum autonomous step limit (" + System::Sysutils::IntToStr(FMaxSteps) + L").");
        return;
    }

    MaybeCompactHistory();
    if (FCallbacks.OnContextTokensChanged)
    {
        FCallbacks.OnContextTokensChanged(
            TAgentLLMClient::EstimateMessagesTokens(FHistory),
            FSettings.ContextLimitTokens);
    }

    ++FCurrentStep;
    FCurrentReasoningChars = 0;
    FLastReasoningUiTick = 0;
    const System::UnicodeString stepPrefix =
        L"Step " + System::Sysutils::IntToStr(FCurrentStep) +
        L"/" + System::Sysutils::IntToStr(FMaxSteps) + L" · ";

    if (FCallbacks.OnStepStarted)
    {
        FCallbacks.OnStepStarted(FCurrentStep, FMaxSteps);
    }
    if (FCallbacks.OnActivityChanged)
    {
        FCallbacks.OnActivityChanged(stepPrefix + L"LLM thinking...", true);
    }
    if (FCallbacks.OnLog)
    {
        FCallbacks.OnLog(
            L"[Agent Step " + System::Sysutils::IntToStr(FCurrentStep) +
            L"/" + System::Sysutils::IntToStr(FMaxSteps) + L"] Thinking...");
    }

    TLLMRequest req;
    req.ServerUrl = FSettings.ServerUrl;
    req.ModelName = FSettings.ModelName;
    req.ApiKey = FSettings.ApiKey;
    req.TimeoutMs = FSettings.TimeoutMs;
    req.Temperature = 0.15;
    req.Stream = true;
    req.ReasoningEffort = FSettings.ReasoningEffort;
    req.Messages = FHistory;
    req.Tools = TAgentLLMClient::BuildAgentToolDefinitions(
        FSettings.ReadOnlyMode, FSettings.EnableWebTools);

    TLLMCallbacks llmCb;
    llmCb.OnTextDelta = [this](const System::UnicodeString& delta) {
        if (!FIsRunning || FCancelToken.IsCancelled()) return;
        if (FCallbacks.OnTextDelta)
        {
            FCallbacks.OnTextDelta(delta);
        }
    };

    llmCb.OnReasoningDelta = [this, stepPrefix](const System::UnicodeString& delta) {
        if (!FIsRunning || FCancelToken.IsCancelled()) return;
        FCurrentReasoningChars += delta.Length();
        const ULONGLONG nowTick = GetTickCount64();
        if (FLastReasoningUiTick == 0 || (nowTick - FLastReasoningUiTick) >= 250)
        {
            FLastReasoningUiTick = nowTick;
            if (FCallbacks.OnActivityChanged)
            {
                FCallbacks.OnActivityChanged(
                    stepPrefix + L"Reasoning (" +
                    System::Sysutils::IntToStr(FCurrentReasoningChars) + L" ch)...",
                    true);
            }
        }
        if (FCallbacks.OnReasoningDelta)
        {
            FCallbacks.OnReasoningDelta(delta);
        }
    };

    llmCb.OnToolCallProgress = [this, stepPrefix](const System::UnicodeString& toolName, int argChars) {
        if (!FIsRunning || FCancelToken.IsCancelled()) return;
        if (FCallbacks.OnActivityChanged)
        {
            FCallbacks.OnActivityChanged(
                stepPrefix + toolName + L" (" + System::Sysutils::IntToStr(argChars) + L" ch)...",
                true);
        }
    };

    llmCb.OnError = [this](const System::UnicodeString& errText) {
        if (!FIsRunning || FCancelToken.IsCancelled()) return;
        if (FCallbacks.OnMessage)
        {
            FCallbacks.OnMessage(L"Agent LLM Error", errText, static_cast<System::Uitypes::TColor>(0x003333D6));
        }
    };

    llmCb.OnCompleted = [this](const TLLMResponse& resp) {
        if (!FIsRunning)
        {
            return;
        }

        if (resp.Cancelled || FCancelToken.IsCancelled())
        {
            FinishAgent(false, true, L"Autonomous agent cancelled by user.");
            return;
        }

        if (!resp.Success)
        {
            FinishAgent(false, false, L"Agent stopped due to LLM error: " + resp.ErrorMessage);
            return;
        }

        if (!resp.Content.IsEmpty() || !resp.ToolCalls.empty())
        {
            TLLMMessage assistantMsg;
            assistantMsg.Role = L"assistant";
            assistantMsg.Content = resp.Content;
            assistantMsg.ToolCalls = resp.ToolCalls;
            FHistory.push_back(assistantMsg);
            if (FCallbacks.OnContextTokensChanged)
            {
                FCallbacks.OnContextTokensChanged(
                    TAgentLLMClient::EstimateMessagesTokens(FHistory),
                    FSettings.ContextLimitTokens);
            }
        }

        if (resp.ToolCalls.empty())
        {
            FFinalAssistantReply = resp.Content;
            FinishAgent(
                true,
                false,
                L"Agent finished in " + System::Sysutils::IntToStr(FCurrentStep) + L" step(s).");
            return;
        }

        FPendingToolCalls = resp.ToolCalls;
        FPendingToolIndex = 0;
        ProcessNextToolCall();
    };

    TLLMCancelToken reqToken = FLLMClient->SendChatCompletionAsync(req, llmCb, FAliveFlag);
    // Связываем локальный токен с токеном активного HTTP-запроса
    std::shared_ptr<std::atomic<bool>> agentFlag = FCancelToken.RawFlag();
    if (agentFlag && agentFlag->load())
    {
        reqToken.Cancel();
    }
}
//---------------------------------------------------------------------------

void __fastcall TAutonomousAgent::ProcessNextToolCall()
{
    if (!FIsRunning || FCancelToken.IsCancelled())
    {
        FinishAgent(false, true, L"Autonomous agent cancelled.");
        return;
    }

    if (FPendingToolIndex >= FPendingToolCalls.size())
    {
        FPendingToolCalls.clear();
        FPendingToolIndex = 0;
        RunNextStep();
        return;
    }

    const TLLMToolCall call = FPendingToolCalls[FPendingToolIndex];
    const System::UnicodeString stepPrefix =
        L"Step " + System::Sysutils::IntToStr(FCurrentStep) +
        L"/" + System::Sysutils::IntToStr(FMaxSteps) + L" · ";

    if (FCallbacks.OnLog)
    {
        FCallbacks.OnLog(
            L"[Tool] " + call.FunctionName +
            (call.ArgumentsJson.Trim().IsEmpty() ? System::UnicodeString() : (L" " + call.ArgumentsJson)));
    }

    if (call.FunctionName == L"get_project_files")
    {
        if (FCallbacks.OnActivityChanged)
        {
            FCallbacks.OnActivityChanged(stepPrefix + L"Reading project files...", true);
        }
        const System::UnicodeString resultJson = TProjectToolExecutor::ExecuteGetProjectFiles();
        if (FCallbacks.OnLog)
        {
            std::unique_ptr<System::Json::TJSONValue> parsed(
                System::Json::TJSONObject::ParseJSONValue(resultJson));
            System::Json::TJSONObject* obj =
                dynamic_cast<System::Json::TJSONObject*>(parsed.get());
            if (obj != nullptr && obj->GetValue(L"file_count") != nullptr)
            {
                FCallbacks.OnLog(
                    L"[Tool Result] get_project_files -> " +
                    obj->GetValue(L"file_count")->Value() + L" file(s)");
            }
            else
            {
                FCallbacks.OnLog(L"[Tool Result] get_project_files -> " + resultJson);
            }
        }
        AppendToolResultAndContinue(call, resultJson);
        return;
    }

    if (call.FunctionName == L"search_in_files")
    {
        if (FCallbacks.OnActivityChanged)
        {
            FCallbacks.OnActivityChanged(stepPrefix + L"Searching project files...", true);
        }
        const System::UnicodeString resultJson =
            TProjectToolExecutor::ExecuteSearchInFiles(call.ArgumentsJson);
        if (FCallbacks.OnLog)
        {
            std::unique_ptr<System::Json::TJSONValue> parsed(
                System::Json::TJSONObject::ParseJSONValue(resultJson));
            System::Json::TJSONObject* obj =
                dynamic_cast<System::Json::TJSONObject*>(parsed.get());
            if (obj != nullptr && obj->GetValue(L"match_count") != nullptr)
            {
                FCallbacks.OnLog(
                    L"[Tool Result] search_in_files -> " +
                    obj->GetValue(L"match_count")->Value() + L" match(es)");
            }
            else
            {
                FCallbacks.OnLog(L"[Tool Result] search_in_files -> " + resultJson.SubString(1, 240));
            }
        }
        AppendToolResultAndContinue(call, resultJson);
        return;
    }

    if (call.FunctionName == L"read_file")
    {
        if (FCallbacks.OnActivityChanged)
        {
            FCallbacks.OnActivityChanged(stepPrefix + L"Reading source file...", true);
        }
        const System::UnicodeString resultJson = TProjectToolExecutor::ExecuteReadFile(call.ArgumentsJson);
        if (FCallbacks.OnLog)
        {
            std::unique_ptr<System::Json::TJSONValue> parsed(
                System::Json::TJSONObject::ParseJSONValue(resultJson));
            System::Json::TJSONObject* obj =
                dynamic_cast<System::Json::TJSONObject*>(parsed.get());
            if (obj != nullptr && obj->GetValue(L"line_count") != nullptr)
            {
                const System::UnicodeString p =
                    obj->GetValue(L"path") ? obj->GetValue(L"path")->Value() : System::UnicodeString();
                FCallbacks.OnLog(
                    L"[Tool Result] read_file -> " +
                    System::Sysutils::ExtractFileName(p) +
                    L" (" + obj->GetValue(L"line_count")->Value() + L" lines)");
            }
            else
            {
                FCallbacks.OnLog(L"[Tool Result] read_file -> " + resultJson.SubString(1, 240));
            }
        }
        AppendToolResultAndContinue(call, resultJson);
        return;
    }

    if (call.FunctionName == L"patch_file" || call.FunctionName == L"edit_file")
    {
        const bool isPatch = (call.FunctionName == L"patch_file");
        if (FCallbacks.OnActivityChanged)
        {
            FCallbacks.OnActivityChanged(
                stepPrefix + (isPatch ? System::UnicodeString(L"Preparing patch...")
                                      : System::UnicodeString(L"Preparing file edit...")),
                true);
        }

        TPendingFileEdit pending;
        System::UnicodeString errJson;
        const bool prepared = isPatch
            ? TProjectToolExecutor::PreparePatchFile(call.ArgumentsJson, FSettings.ReadOnlyMode, pending, errJson)
            : TProjectToolExecutor::PrepareEditFile(call.ArgumentsJson, FSettings.ReadOnlyMode, pending, errJson);

        if (!prepared)
        {
            if (FCallbacks.OnLog)
            {
                FCallbacks.OnLog(L"[" + call.FunctionName + L" blocked/error] " + errJson);
            }
            AppendToolResultAndContinue(call, errJson);
            return;
        }

        pending.ToolCallId = call.Id;
        const System::UnicodeString fileName = System::Sysutils::ExtractFileName(pending.FilePath);
        const System::UnicodeString diffBody =
            pending.DiffPreview.IsEmpty()
                ? BuildEditPreviewSnippet(pending.NewContent)
                : pending.DiffPreview;

        if (FSettings.AutoApproveEdits && !FSettings.ReadOnlyMode)
        {
            const System::UnicodeString title = isPatch
                ? (L"Auto-Applied Patch: " + fileName + L" (" +
                   System::Sysutils::IntToStr(pending.StartLine) + L".." +
                   System::Sysutils::IntToStr(pending.EndLine) + L")")
                : (L"Auto-Applied Edit: " + fileName);

            if (FCallbacks.OnDiff)
            {
                FCallbacks.OnDiff(title, diffBody);
            }
            else if (FCallbacks.OnMessage)
            {
                FCallbacks.OnMessage(title, diffBody, static_cast<System::Uitypes::TColor>(0x001D7A3C));
            }

            if (FCallbacks.OnActivityChanged)
            {
                FCallbacks.OnActivityChanged(stepPrefix + L"Auto-applying edit...", true);
            }

            const System::UnicodeString resultJson = TProjectToolExecutor::ApplyPreparedEdit(pending);
            if (FErrorFixer && resultJson.Pos(L"\"applied\"") > 0)
            {
                FErrorFixer->MarkFileEdited(pending.FilePath);
            }
            if (FCallbacks.OnLog)
            {
                FCallbacks.OnLog(
                    L"[" + call.FunctionName + L"] Auto-approved and applied to " +
                    fileName + L" (Undo supported via Ctrl+Z).");
            }
            AppendToolResultAndContinue(call, resultJson);
            return;
        }

        FPendingEdit = pending;
        FHasPendingEdit = true;

        if (FCallbacks.OnEditConfirmationRequired)
        {
            FCallbacks.OnEditConfirmationRequired(FPendingEdit);
            return;
        }

        if (FCallbacks.OnMessage)
        {
            const System::UnicodeString title = isPatch
                ? (L"Proposed Patch: " + fileName + L" (" +
                   System::Sysutils::IntToStr(pending.StartLine) + L".." +
                   System::Sysutils::IntToStr(pending.EndLine) + L")")
                : (L"Proposed Edit: " + fileName);
            FCallbacks.OnMessage(title, diffBody, static_cast<System::Uitypes::TColor>(0x000088CC));
        }

        // Fallback, если UI-коллбэк не привязан — безопасный отказ без перезаписи
        FHasPendingEdit = false;
        AppendToolResultAndContinue(
            call,
            L"{\"status\":\"rejected\",\"reason\":\"No UI confirmation handler attached.\"}");
        return;
    }

    if (call.FunctionName == L"compile_project")
    {
        if (FCallbacks.OnActivityChanged)
        {
            FCallbacks.OnActivityChanged(stepPrefix + L"Compiling project...", true);
        }
        if (FCallbacks.OnLog)
        {
            FCallbacks.OnLog(L"[compile_project] Building active project (MSBuild async)...");
        }

        TProjectToolExecutor::ExecuteCompileProjectAsync(
            FCancelToken.RawFlag(),
            FAliveFlag,
            FErrorFixer,
            [this, call](const System::UnicodeString& resultJson) {
                if (!FIsRunning)
                {
                    return;
                }
                if (FCallbacks.OnLog)
                {
                    const bool ok = resultJson.Pos(L"\"success\":true") > 0;
                    if (ok)
                    {
                        FCallbacks.OnLog(L"[compile_project] Build succeeded.");
                    }
                    else
                    {
                        System::UnicodeString summary = L"[compile_project] Build failed (diagnostics sent to model).";
                        if (FErrorFixer && FErrorFixer->HasDiagnostics())
                        {
                            TCompilerDiagnostic primary;
                            if (FErrorFixer->GetPrimaryDiagnostic(primary))
                            {
                                summary = L"[compile_project] " +
                                          TCompilerErrorFixer::FormatDiagnosticLine(primary);
                            }
                        }
                        FCallbacks.OnLog(summary);
                    }
                }
                AppendToolResultAndContinue(call, resultJson);
            });
        return;
    }

    if (call.FunctionName == L"list_external_dir")
    {
        if (FCallbacks.OnActivityChanged)
        {
            FCallbacks.OnActivityChanged(stepPrefix + L"Listing external directory...", true);
        }
        const System::UnicodeString resultJson =
            TWebToolHelper::ExecuteListExternalDir(call.ArgumentsJson);
        if (FCallbacks.OnLog)
        {
            std::unique_ptr<System::Json::TJSONValue> parsed(
                System::Json::TJSONObject::ParseJSONValue(resultJson));
            System::Json::TJSONObject* obj =
                dynamic_cast<System::Json::TJSONObject*>(parsed.get());
            if (obj != nullptr && obj->GetValue(L"entry_count") != nullptr)
            {
                FCallbacks.OnLog(
                    L"[Tool Result] list_external_dir -> " +
                    obj->GetValue(L"entry_count")->Value() + L" entry(ies)");
            }
            else
            {
                FCallbacks.OnLog(L"[Tool Result] list_external_dir -> " + resultJson.SubString(1, 240));
            }
        }
        AppendToolResultAndContinue(call, resultJson);
        return;
    }

    if (call.FunctionName == L"search_external_dir")
    {
        if (FCallbacks.OnActivityChanged)
        {
            FCallbacks.OnActivityChanged(stepPrefix + L"Searching external directory...", true);
        }
        const System::UnicodeString resultJson =
            TWebToolHelper::ExecuteSearchExternalDir(call.ArgumentsJson);
        if (FCallbacks.OnLog)
        {
            std::unique_ptr<System::Json::TJSONValue> parsed(
                System::Json::TJSONObject::ParseJSONValue(resultJson));
            System::Json::TJSONObject* obj =
                dynamic_cast<System::Json::TJSONObject*>(parsed.get());
            if (obj != nullptr && obj->GetValue(L"match_count") != nullptr)
            {
                FCallbacks.OnLog(
                    L"[Tool Result] search_external_dir -> " +
                    obj->GetValue(L"match_count")->Value() + L" match(es)");
            }
            else
            {
                FCallbacks.OnLog(L"[Tool Result] search_external_dir -> " + resultJson.SubString(1, 240));
            }
        }
        AppendToolResultAndContinue(call, resultJson);
        return;
    }

    if (call.FunctionName == L"fetch_url" ||
        call.FunctionName == L"github_browse" ||
        call.FunctionName == L"search_web")
    {
        if (!FSettings.EnableWebTools)
        {
            const System::UnicodeString errJson =
                MakeErrorJson(L"Web tools are disabled in Settings.");
            if (FCallbacks.OnLog)
            {
                FCallbacks.OnLog(L"[" + call.FunctionName + L" disabled] " + errJson);
            }
            AppendToolResultAndContinue(call, errJson);
            return;
        }

        System::UnicodeString phaseLabel = L"Fetching web page...";
        if (call.FunctionName == L"github_browse")
        {
            phaseLabel = L"Browsing GitHub repo...";
        }
        else if (call.FunctionName == L"search_web")
        {
            phaseLabel = L"Searching the web...";
        }
        if (FCallbacks.OnActivityChanged)
        {
            FCallbacks.OnActivityChanged(stepPrefix + phaseLabel, true);
        }

        auto onWebDone = [this, call](const System::UnicodeString& resultJson) {
            if (!FIsRunning || FCancelToken.IsCancelled())
            {
                return;
            }
            if (FCallbacks.OnLog)
            {
                FCallbacks.OnLog(
                    L"[Tool Result] " + call.FunctionName + L" -> " +
                    System::Sysutils::IntToStr(resultJson.Length()) + L" chars JSON");
            }
            AppendToolResultAndContinue(call, resultJson);
        };

        if (call.FunctionName == L"fetch_url")
        {
            TWebToolHelper::ExecuteFetchUrlAsync(
                call.ArgumentsJson,
                FSettings.GitHubToken,
                FCancelToken.RawFlag(),
                FAliveFlag,
                onWebDone);
        }
        else if (call.FunctionName == L"github_browse")
        {
            TWebToolHelper::ExecuteGitHubBrowseAsync(
                call.ArgumentsJson,
                FSettings.GitHubToken,
                FCancelToken.RawFlag(),
                FAliveFlag,
                onWebDone);
        }
        else
        {
            TWebToolHelper::ExecuteSearchWebAsync(
                call.ArgumentsJson,
                FCancelToken.RawFlag(),
                FAliveFlag,
                onWebDone);
        }
        return;
    }

    AppendToolResultAndContinue(
        call,
        MakeErrorJson(L"Unknown tool requested: " + call.FunctionName));
}
//---------------------------------------------------------------------------

void __fastcall TAutonomousAgent::ConfirmPendingEdit(bool AApproved)
{
    if (!FIsRunning || !FHasPendingEdit)
    {
        return;
    }

    const TPendingFileEdit pending = FPendingEdit;
    FHasPendingEdit = false;

    if (FPendingToolIndex >= FPendingToolCalls.size())
    {
        return;
    }

    const TLLMToolCall call = FPendingToolCalls[FPendingToolIndex];

    if (AApproved)
    {
        if (FCallbacks.OnActivityChanged)
        {
            FCallbacks.OnActivityChanged(L"Applying edit...", true);
        }
        const System::UnicodeString resultJson = TProjectToolExecutor::ApplyPreparedEdit(pending);
        if (FErrorFixer && resultJson.Pos(L"\"applied\"") > 0)
        {
            FErrorFixer->MarkFileEdited(pending.FilePath);
        }
        if (FCallbacks.OnLog)
        {
            FCallbacks.OnLog(
                L"[edit_file] Applied edit to " +
                System::Sysutils::ExtractFileName(pending.FilePath) +
                L" (Undo supported via Ctrl+Z).");
        }
        AppendToolResultAndContinue(call, resultJson);
    }
    else
    {
        if (FCallbacks.OnLog)
        {
            FCallbacks.OnLog(
                L"[edit_file] User rejected edit to " +
                System::Sysutils::ExtractFileName(pending.FilePath) + L".");
        }
        AppendToolResultAndContinue(
            call,
            L"{\"status\":\"rejected\",\"reason\":\"User declined the proposed file edit in chat.\"}");
    }
}
//---------------------------------------------------------------------------

void __fastcall TAutonomousAgent::AppendToolResultAndContinue(
    const TLLMToolCall& ACall,
    const System::UnicodeString& AResultJson)
{
    TLLMMessage toolMsg;
    toolMsg.Role = L"tool";
    toolMsg.ToolCallId = ACall.Id;
    toolMsg.Name = ACall.FunctionName;
    toolMsg.Content = AResultJson;
    FHistory.push_back(toolMsg);

    ++FPendingToolIndex;
    ProcessNextToolCall();
}
//---------------------------------------------------------------------------

void __fastcall TAutonomousAgent::FinishAgent(
    bool ASuccess,
    bool ACancelled,
    const System::UnicodeString& ASummary)
{
    if (!FIsRunning)
    {
        return;
    }

    FIsRunning = false;
    FHasPendingEdit = false;
    FPendingToolCalls.clear();
    FPendingToolIndex = 0;

    if (FCallbacks.OnFinished)
    {
        FCallbacks.OnFinished(ASuccess, ACancelled, ASummary);
    }
}
//---------------------------------------------------------------------------
