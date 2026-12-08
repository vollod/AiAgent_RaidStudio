//---------------------------------------------------------------------------
#pragma hdrstop

#include "EditorHelper.h"
#include <System.SysUtils.hpp>
#include <System.IOUtils.hpp>
#include <Winapi.Windows.hpp>
#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

namespace
{
    std::vector<System::UnicodeString> SplitLinesPreserveEmpty(const System::UnicodeString& AText)
    {
        std::vector<System::UnicodeString> lines;
        const int len = AText.Length();
        int lineStart = 1;

        for (int i = 1; i <= len; ++i)
        {
            const wchar_t ch = AText[i];
            if (ch == L'\r' || ch == L'\n')
            {
                lines.push_back(AText.SubString(lineStart, i - lineStart));
                if (ch == L'\r' && i + 1 <= len && AText[i + 1] == L'\n')
                {
                    ++i;
                }
                lineStart = i + 1;
            }
        }

        if (lineStart <= len + 1)
        {
            lines.push_back(AText.SubString(lineStart, len - lineStart + 1));
        }

        return lines;
    }

    System::UnicodeString NormalizeToCRLF(const System::UnicodeString& AText)
    {
        System::UnicodeString normalized = System::Sysutils::StringReplace(
            AText,
            L"\r\n",
            L"\n",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
        normalized = System::Sysutils::StringReplace(
            normalized,
            L"\n",
            L"\r\n",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
        return normalized;
    }

    bool __fastcall IsValidUtf8Bytes(const unsigned char* AData, int ALength)
    {
        if (AData == nullptr || ALength <= 0)
        {
            return true;
        }
        return ::MultiByteToWideChar(
                   CP_UTF8,
                   MB_ERR_INVALID_CHARS,
                   reinterpret_cast<const char*>(AData),
                   ALength,
                   nullptr,
                   0) > 0;
    }

    System::UnicodeString DecodeBytesSmart(const System::DynamicArray<System::Byte>& ABytes)
    {
        if (ABytes.Length == 0)
        {
            return L"";
        }
        if (ABytes.Length >= 3 &&
            ABytes[0] == 0xEF &&
            ABytes[1] == 0xBB &&
            ABytes[2] == 0xBF)
        {
            if (ABytes.Length == 3)
            {
                return L"";
            }
            System::DynamicArray<System::Byte> trimmed;
            trimmed.Length = ABytes.Length - 3;
            std::memcpy(&trimmed[0], &ABytes[3], static_cast<size_t>(trimmed.Length));
            return System::Sysutils::TEncoding::UTF8->GetString(trimmed);
        }
        if (ABytes.Length >= 2 &&
            ABytes[0] == 0xFF &&
            ABytes[1] == 0xFE)
        {
            if (ABytes.Length == 2)
            {
                return L"";
            }
            System::DynamicArray<System::Byte> trimmed;
            trimmed.Length = ABytes.Length - 2;
            std::memcpy(&trimmed[0], &ABytes[2], static_cast<size_t>(trimmed.Length));
            return System::Sysutils::TEncoding::Unicode->GetString(trimmed);
        }
        try
        {
            if (IsValidUtf8Bytes(&ABytes[0], ABytes.Length))
            {
                return System::Sysutils::TEncoding::UTF8->GetString(ABytes);
            }
            return System::Sysutils::TEncoding::Default->GetString(ABytes);
        }
        catch (...)
        {
            return System::Sysutils::TEncoding::Default->GetString(ABytes);
        }
    }
}

//---------------------------------------------------------------------------

TEditorContext::TEditorContext()
    : IsValid(false)
    , CursorLine(1)
    , CursorColumn(1)
    , TotalLines(0)
    , HasSelection(false)
{
}
//---------------------------------------------------------------------------

bool __fastcall TEditorHelper::IsDfmFilePath(const System::UnicodeString& AFilePath)
{
    const System::UnicodeString ext =
        System::Sysutils::LowerCase(System::Sysutils::ExtractFileExt(AFilePath.Trim()));
    return ext == L".dfm" || ext == L".fmx";
}
//---------------------------------------------------------------------------

Toolsapi::_di_IOTAEditView __fastcall TEditorHelper::GetActiveEditView()
{
    if (!Toolsapi::BorlandIDEServices)
    {
        return Toolsapi::_di_IOTAEditView();
    }

    Toolsapi::_di_IOTAEditorServices editorServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::IOTAEditorServices),
            reinterpret_cast<void**>(&editorServices)) == S_OK &&
        editorServices)
    {
        if (Toolsapi::_di_IOTAEditView topView = editorServices->GetTopView())
        {
            return topView;
        }
    }

    Toolsapi::_di_IOTAModuleServices moduleServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::IOTAModuleServices),
            reinterpret_cast<void**>(&moduleServices)) == S_OK &&
        moduleServices)
    {
        if (Toolsapi::_di_IOTAModule currentModule = moduleServices->CurrentModule())
        {
            if (Toolsapi::_di_IOTAEditor currentEditor = currentModule->GetCurrentEditor())
            {
                Toolsapi::_di_IOTASourceEditor srcEditor;
                if (currentEditor->QueryInterface(
                        __uuidof(Toolsapi::IOTASourceEditor),
                        reinterpret_cast<void**>(&srcEditor)) == S_OK &&
                    srcEditor && srcEditor->GetEditViewCount() > 0)
                {
                    return srcEditor->GetEditView(0);
                }
            }

            const int fileCount = currentModule->GetModuleFileCount();
            for (int i = 0; i < fileCount; ++i)
            {
                if (Toolsapi::_di_IOTAEditor ed = currentModule->GetModuleFileEditor(i))
                {
                    Toolsapi::_di_IOTASourceEditor srcEditor;
                    if (ed->QueryInterface(
                            __uuidof(Toolsapi::IOTASourceEditor),
                            reinterpret_cast<void**>(&srcEditor)) == S_OK &&
                        srcEditor && srcEditor->GetEditViewCount() > 0)
                    {
                        return srcEditor->GetEditView(0);
                    }
                }
            }
        }
    }

    return Toolsapi::_di_IOTAEditView();
}
//---------------------------------------------------------------------------

Toolsapi::_di_IOTASourceEditor __fastcall TEditorHelper::GetSourceEditorForFile(
    const System::UnicodeString& AFilePath)
{
    if (!Toolsapi::BorlandIDEServices || AFilePath.Trim().IsEmpty())
    {
        return Toolsapi::_di_IOTASourceEditor();
    }

    Toolsapi::_di_IOTAEditorServices editorServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::IOTAEditorServices),
            reinterpret_cast<void**>(&editorServices)) == S_OK &&
        editorServices)
    {
        Toolsapi::_di_IOTAEditBufferIterator iter;
        if (editorServices->GetEditBufferIterator(iter) && iter)
        {
            const int count = iter->GetCount();
            for (int i = 0; i < count; ++i)
            {
                if (Toolsapi::_di_IOTAEditBuffer buf = iter->GetEditBuffer(i))
                {
                    if (System::Sysutils::SameFileName(buf->GetFileName(), AFilePath))
                    {
                        Toolsapi::_di_IOTASourceEditor srcEditor;
                        if (buf->QueryInterface(
                                __uuidof(Toolsapi::IOTASourceEditor),
                                reinterpret_cast<void**>(&srcEditor)) == S_OK &&
                            srcEditor)
                        {
                            return srcEditor;
                        }
                    }
                }
            }
        }
    }

    Toolsapi::_di_IOTAModuleServices moduleServices;
    if (Toolsapi::BorlandIDEServices->QueryInterface(
            __uuidof(Toolsapi::IOTAModuleServices),
            reinterpret_cast<void**>(&moduleServices)) == S_OK &&
        moduleServices)
    {
        if (Toolsapi::_di_IOTAModule mod = moduleServices->FindModule(AFilePath))
        {
            const int count = mod->GetModuleFileCount();
            for (int i = 0; i < count; ++i)
            {
                if (Toolsapi::_di_IOTAEditor ed = mod->GetModuleFileEditor(i))
                {
                    if (System::Sysutils::SameFileName(ed->GetFileName(), AFilePath))
                    {
                        Toolsapi::_di_IOTASourceEditor srcEditor;
                        if (ed->QueryInterface(
                                __uuidof(Toolsapi::IOTASourceEditor),
                                reinterpret_cast<void**>(&srcEditor)) == S_OK &&
                            srcEditor)
                        {
                            return srcEditor;
                        }
                    }
                }
            }
        }
    }

    return Toolsapi::_di_IOTASourceEditor();
}
//---------------------------------------------------------------------------

bool __fastcall TEditorHelper::ReadSourceEditorUtf8(
    const Toolsapi::_di_IOTASourceEditor& ASourceEditor,
    System::UnicodeString& AOutText)
{
    AOutText = L"";
    if (!ASourceEditor)
    {
        return false;
    }

    Toolsapi::_di_IOTAEditReader reader = ASourceEditor->CreateReader();
    if (!reader)
    {
        return false;
    }

    std::string utf8Buffer;
    const System::LongInt chunkSize = 16384;
    std::vector<char> chunk(static_cast<size_t>(chunkSize), 0);
    System::LongInt pos = 0;

    while (true)
    {
        const System::LongInt bytesRead = reader->GetText(pos, chunk.data(), chunkSize);
        if (bytesRead <= 0)
        {
            break;
        }

        utf8Buffer.append(chunk.data(), static_cast<size_t>(bytesRead));
        pos += bytesRead;

        if (bytesRead < chunkSize)
        {
            break;
        }
    }

    // Немедленно освобождаем reader, чтобы не блокировать CreateUndoableWriter
    reader = nullptr;

    if (utf8Buffer.empty())
    {
        AOutText = L"";
        return true;
    }

    size_t offset = 0;
    if (utf8Buffer.size() >= 3 &&
        static_cast<unsigned char>(utf8Buffer[0]) == 0xEF &&
        static_cast<unsigned char>(utf8Buffer[1]) == 0xBB &&
        static_cast<unsigned char>(utf8Buffer[2]) == 0xBF)
    {
        offset = 3;
    }

    const size_t payloadSize = utf8Buffer.size() - offset;
    if (payloadSize == 0)
    {
        AOutText = L"";
        return true;
    }

    System::DynamicArray<System::Byte> rawBytes;
    rawBytes.Length = static_cast<int>(payloadSize);
    std::memcpy(&rawBytes[0], utf8Buffer.data() + offset, payloadSize);

    AOutText = System::Sysutils::TEncoding::UTF8->GetString(rawBytes);
    return true;
}
//---------------------------------------------------------------------------

bool __fastcall TEditorHelper::ReadFileOrBuffer(
    const System::UnicodeString& AFilePath,
    System::UnicodeString& AOutText,
    bool& AFromOpenBuffer)
{
    AOutText = L"";
    AFromOpenBuffer = false;

    if (Toolsapi::_di_IOTASourceEditor srcEditor = GetSourceEditorForFile(AFilePath))
    {
        AFromOpenBuffer = true;
        return ReadSourceEditorUtf8(srcEditor, AOutText);
    }

    if (!System::Sysutils::FileExists(AFilePath))
    {
        return false;
    }

    if (IsDfmFilePath(AFilePath))
    {
        try
        {
            const System::DynamicArray<System::Byte> bytes =
                System::Ioutils::TFile::ReadAllBytes(AFilePath);
            const bool isBinaryDfm =
                (bytes.Length >= 4 &&
                 bytes[0] == 0x54 && bytes[1] == 0x50 && bytes[2] == 0x46 && bytes[3] == 0x30) ||
                (bytes.Length >= 1 && bytes[0] == 0xFF);

            if (isBinaryDfm)
            {
                std::unique_ptr<System::Classes::TMemoryStream> binStream(
                    new System::Classes::TMemoryStream());
                binStream->WriteBuffer(&bytes[0], bytes.Length);
                binStream->Position = 0;

                std::unique_ptr<System::Classes::TMemoryStream> textStream(
                    new System::Classes::TMemoryStream());
                System::Classes::ObjectBinaryToText(binStream.get(), textStream.get());

                if (textStream->Size > 0 && textStream->Memory != nullptr)
                {
                    System::DynamicArray<System::Byte> txtBytes;
                    txtBytes.Length = static_cast<int>(textStream->Size);
                    std::memcpy(&txtBytes[0], textStream->Memory, static_cast<size_t>(textStream->Size));
                    AOutText = DecodeBytesSmart(txtBytes);
                }
                return true;
            }

            AOutText = DecodeBytesSmart(bytes);
            return true;
        }
        catch (...)
        {
            // Fallback ниже
        }
    }

    try
    {
        const System::DynamicArray<System::Byte> bytes =
            System::Ioutils::TFile::ReadAllBytes(AFilePath);
        AOutText = DecodeBytesSmart(bytes);
        return true;
    }
    catch (...)
    {
        return false;
    }
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TEditorHelper::ExtractLineWindow(
    const System::UnicodeString& AText,
    int ACenterLine,
    int ALinesBefore,
    int ALinesAfter,
    int& AOutTotalLines,
    System::UnicodeString* AOutBeforeText,
    System::UnicodeString* AOutAfterText)
{
    const std::vector<System::UnicodeString> lines = SplitLinesPreserveEmpty(AText);
    AOutTotalLines = static_cast<int>(lines.size());

    if (AOutTotalLines == 0)
    {
        if (AOutBeforeText != nullptr) *AOutBeforeText = L"";
        if (AOutAfterText != nullptr) *AOutAfterText = L"";
        return L"";
    }

    const int safeCenter = std::max(1, std::min(ACenterLine, AOutTotalLines));
    const int startLine = std::max(1, safeCenter - std::max(0, ALinesBefore));
    const int endLine = std::min(AOutTotalLines, safeCenter + std::max(0, ALinesAfter));

    if (AOutBeforeText != nullptr)
    {
        System::UnicodeString before;
        for (int line = startLine; line <= safeCenter; ++line)
        {
            if (line > startLine) before += L"\r\n";
            before += lines[static_cast<size_t>(line - 1)];
        }
        *AOutBeforeText = before;
    }

    if (AOutAfterText != nullptr)
    {
        System::UnicodeString after;
        for (int line = safeCenter + 1; line <= endLine; ++line)
        {
            if (line > safeCenter + 1) after += L"\r\n";
            after += lines[static_cast<size_t>(line - 1)];
        }
        *AOutAfterText = after;
    }

    System::UnicodeString snippet;
    for (int line = startLine; line <= endLine; ++line)
    {
        if (line > startLine)
        {
            snippet += L"\r\n";
        }
        const System::UnicodeString marker = (line == safeCenter) ? L">" : L" ";
        System::UnicodeString numStr = System::Sysutils::IntToStr(line);
        while (numStr.Length() < 4)
        {
            numStr = L" " + numStr;
        }
        snippet += marker + L" " + numStr + L" | " + lines[static_cast<size_t>(line - 1)];
    }

    return snippet;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TEditorHelper::ExtractLineWindowWithBounds(
    const System::UnicodeString& AText,
    int ACenterLine,
    int ALinesBefore,
    int ALinesAfter,
    int& AOutStartLine,
    int& AOutEndLine,
    int& AOutTotalLines,
    System::UnicodeString* AOutRawSlice)
{
    const std::vector<System::UnicodeString> lines = SplitLinesPreserveEmpty(AText);
    AOutTotalLines = static_cast<int>(lines.size());

    if (AOutTotalLines == 0)
    {
        AOutStartLine = 1;
        AOutEndLine = 1;
        if (AOutRawSlice != nullptr) *AOutRawSlice = L"";
        return L"";
    }

    const int safeCenter = std::max(1, std::min(ACenterLine, AOutTotalLines));
    AOutStartLine = std::max(1, safeCenter - std::max(0, ALinesBefore));
    AOutEndLine = std::min(AOutTotalLines, safeCenter + std::max(0, ALinesAfter));

    if (AOutRawSlice != nullptr)
    {
        System::UnicodeString raw;
        for (int line = AOutStartLine; line <= AOutEndLine; ++line)
        {
            if (line > AOutStartLine) raw += L"\r\n";
            raw += lines[static_cast<size_t>(line - 1)];
        }
        *AOutRawSlice = raw;
    }

    System::UnicodeString snippet;
    for (int line = AOutStartLine; line <= AOutEndLine; ++line)
    {
        if (line > AOutStartLine)
        {
            snippet += L"\r\n";
        }
        const System::UnicodeString marker = (line == safeCenter) ? L">" : L" ";
        System::UnicodeString numStr = System::Sysutils::IntToStr(line);
        while (numStr.Length() < 4)
        {
            numStr = L" " + numStr;
        }
        snippet += marker + L" " + numStr + L" | " + lines[static_cast<size_t>(line - 1)];
    }

    return snippet;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TEditorHelper::BuildLineDiff(
    const System::UnicodeString& AOldText,
    const System::UnicodeString& ANewText,
    int AStartLine,
    int AMaxOutputLines)
{
    const std::vector<System::UnicodeString> oldLines = SplitLinesPreserveEmpty(AOldText);
    const std::vector<System::UnicodeString> newLines = SplitLinesPreserveEmpty(ANewText);
    const int baseLine = std::max(1, AStartLine);
    const int maxOut = std::max(20, AMaxOutputLines);

    size_t prefix = 0;
    while (prefix < oldLines.size() && prefix < newLines.size() &&
           oldLines[prefix] == newLines[prefix])
    {
        ++prefix;
    }

    size_t oldEnd = oldLines.size();
    size_t newEnd = newLines.size();
    while (oldEnd > prefix && newEnd > prefix &&
           oldLines[oldEnd - 1] == newLines[newEnd - 1])
    {
        --oldEnd;
        --newEnd;
    }

    if (prefix == oldLines.size() && prefix == newLines.size())
    {
        return L"(No line changes detected)";
    }

    struct TDiffEntry
    {
        wchar_t Op; // ' ', '-', '+'
        System::UnicodeString Text;
    };
    std::vector<TDiffEntry> diffEntries;

    const size_t ctxBeforeStart = (prefix > 2) ? (prefix - 2) : 0;
    for (size_t i = ctxBeforeStart; i < prefix; ++i)
    {
        diffEntries.push_back(TDiffEntry{L' ', oldLines[i]});
    }

    const size_t oldMidCount = oldEnd - prefix;
    const size_t newMidCount = newEnd - prefix;

    if (oldMidCount > 0 && newMidCount > 0 && (oldMidCount * newMidCount) <= 40000)
    {
        const size_t cols = newMidCount + 1;
        std::vector<int> dp((oldMidCount + 1) * cols, 0);
        for (size_t i = oldMidCount; i > 0; --i)
        {
            const size_t oi = i - 1;
            for (size_t j = newMidCount; j > 0; --j)
            {
                const size_t nj = j - 1;
                if (oldLines[prefix + oi] == newLines[prefix + nj])
                {
                    dp[oi * cols + nj] = dp[(oi + 1) * cols + (nj + 1)] + 1;
                }
                else
                {
                    dp[oi * cols + nj] = std::max(
                        dp[(oi + 1) * cols + nj],
                        dp[oi * cols + (nj + 1)]);
                }
            }
        }

        size_t i = 0;
        size_t j = 0;
        while (i < oldMidCount && j < newMidCount)
        {
            if (oldLines[prefix + i] == newLines[prefix + j])
            {
                diffEntries.push_back(TDiffEntry{L' ', oldLines[prefix + i]});
                ++i;
                ++j;
            }
            else if (dp[(i + 1) * cols + j] >= dp[i * cols + (j + 1)])
            {
                diffEntries.push_back(TDiffEntry{L'-', oldLines[prefix + i]});
                ++i;
            }
            else
            {
                diffEntries.push_back(TDiffEntry{L'+', newLines[prefix + j]});
                ++j;
            }
        }
        while (i < oldMidCount)
        {
            diffEntries.push_back(TDiffEntry{L'-', oldLines[prefix + i]});
            ++i;
        }
        while (j < newMidCount)
        {
            diffEntries.push_back(TDiffEntry{L'+', newLines[prefix + j]});
            ++j;
        }
    }
    else
    {
        for (size_t i = prefix; i < oldEnd; ++i)
        {
            diffEntries.push_back(TDiffEntry{L'-', oldLines[i]});
        }
        for (size_t j = prefix; j < newEnd; ++j)
        {
            diffEntries.push_back(TDiffEntry{L'+', newLines[j]});
        }
    }

    const size_t ctxAfterEnd = std::min(oldLines.size(), oldEnd + 2);
    for (size_t i = oldEnd; i < ctxAfterEnd; ++i)
    {
        diffEntries.push_back(TDiffEntry{L' ', oldLines[i]});
    }

    const int hunkStartLine = baseLine + static_cast<int>(ctxBeforeStart);
    const int hunkOldLen = static_cast<int>(ctxAfterEnd - ctxBeforeStart);
    const int hunkNewLen = static_cast<int>((newEnd - prefix) + (prefix - ctxBeforeStart) + (ctxAfterEnd - oldEnd));

    System::UnicodeString result =
        L"--- Было\r\n"
        L"+++ Стало\r\n"
        L"@@ -" + System::Sysutils::IntToStr(hunkStartLine) + L"," + System::Sysutils::IntToStr(hunkOldLen) +
        L" +" + System::Sysutils::IntToStr(hunkStartLine) + L"," + System::Sysutils::IntToStr(hunkNewLen) + L" @@";

    const int emitCount = std::min(maxOut, static_cast<int>(diffEntries.size()));
    for (int k = 0; k < emitCount; ++k)
    {
        const TDiffEntry& e = diffEntries[static_cast<size_t>(k)];
        result += L"\r\n";
        result += e.Op;
        result += L" ";
        result += e.Text;
    }

    if (static_cast<int>(diffEntries.size()) > emitCount)
    {
        const int hidden = static_cast<int>(diffEntries.size()) - emitCount;
        result += L"\r\n... [diff truncated, +" + System::Sysutils::IntToStr(hidden) + L" more line(s)]";
    }

    return result;
}
//---------------------------------------------------------------------------

TEditorContext __fastcall TEditorHelper::CaptureActiveContext(int ALinesBefore, int ALinesAfter)
{
    TEditorContext ctx;

    Toolsapi::_di_IOTAEditView editView = GetActiveEditView();
    if (!editView)
    {
        return ctx;
    }

    Toolsapi::_di_IOTAEditBuffer editBuffer = editView->GetBuffer();
    if (!editBuffer)
    {
        return ctx;
    }

    Toolsapi::_di_IOTASourceEditor sourceEditor;
    if (editBuffer->QueryInterface(
            __uuidof(Toolsapi::IOTASourceEditor),
            reinterpret_cast<void**>(&sourceEditor)) != S_OK ||
        !sourceEditor)
    {
        return ctx;
    }

    ctx.IsValid = true;
    ctx.FilePath = sourceEditor->GetFileName();

    const Toolsapi::TOTAEditPos cursorPos = editView->GetCursorPos();
    ctx.CursorLine = cursorPos.Line;
    ctx.CursorColumn = cursorPos.Col;

    if (Toolsapi::_di_IOTAEditBlock block = editView->GetBlock())
    {
        if (block->GetIsValid() && block->GetVisible() && block->GetSize() > 0)
        {
            ctx.HasSelection = true;
            ctx.SelectedText = block->GetText();
        }
    }

    System::UnicodeString fullText;
    if (ReadSourceEditorUtf8(sourceEditor, fullText))
    {
        ctx.SurroundingSnippet = ExtractLineWindow(
            fullText,
            ctx.CursorLine,
            ALinesBefore,
            ALinesAfter,
            ctx.TotalLines,
            &ctx.BeforeCursorText,
            &ctx.AfterCursorText);
    }

    return ctx;
}
//---------------------------------------------------------------------------

bool __fastcall TEditorHelper::InsertOrReplaceAtCursor(
    const System::UnicodeString& ANewText,
    System::UnicodeString& AOutError)
{
    AOutError = L"";

    Toolsapi::_di_IOTAEditView editView = GetActiveEditView();
    if (!editView)
    {
        AOutError = L"No active code editor view.";
        return false;
    }

    Toolsapi::_di_IOTAEditBuffer editBuffer = editView->GetBuffer();
    if (!editBuffer)
    {
        AOutError = L"Active editor has no buffer.";
        return false;
    }

    if (editBuffer->GetIsReadOnly())
    {
        AOutError = L"Active editor buffer is read-only.";
        return false;
    }

    Toolsapi::_di_IOTASourceEditor sourceEditor;
    if (editBuffer->QueryInterface(
            __uuidof(Toolsapi::IOTASourceEditor),
            reinterpret_cast<void**>(&sourceEditor)) != S_OK ||
        !sourceEditor)
    {
        AOutError = L"Failed to acquire IOTASourceEditor.";
        return false;
    }

    System::LongInt startBytePos = 0;
    System::LongInt endBytePos = 0;

    Toolsapi::_di_IOTAEditBlock block = editView->GetBlock();
    if (block && block->GetIsValid() && block->GetVisible() && block->GetSize() > 0)
    {
        const Toolsapi::TOTACharPos startCharPos = sourceEditor->GetBlockStart();
        const Toolsapi::TOTACharPos endCharPos = sourceEditor->GetBlockAfter();
        startBytePos = editView->CharPosToPos(startCharPos);
        endBytePos = editView->CharPosToPos(endCharPos);

        if (endBytePos < startBytePos)
        {
            std::swap(startBytePos, endBytePos);
        }
    }
    else
    {
        Toolsapi::TOTAEditPos curEdPos = editView->GetCursorPos();
        Toolsapi::TOTACharPos curCharPos{};
        editView->ConvertPos(true, curEdPos, curCharPos);
        startBytePos = editView->CharPosToPos(curCharPos);
        endBytePos = startBytePos;
    }

    const System::UnicodeString normalizedText = NormalizeToCRLF(ANewText);
    const System::UTF8String utf8Text(normalizedText);

    Toolsapi::_di_IOTAEditWriter writer = sourceEditor->CreateUndoableWriter();
    if (!writer)
    {
        AOutError = L"Failed to create undoable IOTAEditWriter.";
        return false;
    }

    writer->CopyTo(startBytePos);
    if (endBytePos > startBytePos)
    {
        writer->DeleteTo(endBytePos);
    }
    if (!utf8Text.IsEmpty())
    {
        writer->Insert(utf8Text);
    }
    writer = nullptr;

    if (block)
    {
        block->Reset();
    }

    const System::LongInt afterBytePos = startBytePos + utf8Text.Length();
    Toolsapi::TOTACharPos afterCharPos = editView->PosToCharPos(afterBytePos);
    Toolsapi::TOTAEditPos afterEditPos{};
    editView->ConvertPos(false, afterEditPos, afterCharPos);
    editView->SetCursorPos(afterEditPos);
    editView->MoveViewToCursor();
    editView->Paint();

    return true;
}
//---------------------------------------------------------------------------

bool __fastcall TEditorHelper::ReplaceEntireBuffer(
    const System::UnicodeString& AFilePath,
    const System::UnicodeString& ANewContent,
    System::UnicodeString& AOutError)
{
    AOutError = L"";

    Toolsapi::_di_IOTASourceEditor sourceEditor = GetSourceEditorForFile(AFilePath);
    if (!sourceEditor && Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAModuleServices moduleServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAModuleServices),
                reinterpret_cast<void**>(&moduleServices)) == S_OK &&
            moduleServices)
        {
            if (moduleServices->OpenModule(AFilePath))
            {
                sourceEditor = GetSourceEditorForFile(AFilePath);
            }
        }
    }

    if (!sourceEditor)
    {
        AOutError = L"Could not open source editor for: " + AFilePath;
        return false;
    }

    Toolsapi::_di_IOTAEditBuffer editBuffer;
    if (sourceEditor->QueryInterface(
            __uuidof(Toolsapi::IOTAEditBuffer),
            reinterpret_cast<void**>(&editBuffer)) == S_OK &&
        editBuffer && editBuffer->GetIsReadOnly())
    {
        AOutError = L"Target buffer is read-only: " + AFilePath;
        return false;
    }

    // Вычисляем точную длину буфера в байтах UTF-8 до открытия writer
    System::LongInt totalBytes = 0;
    if (Toolsapi::_di_IOTAEditReader reader = sourceEditor->CreateReader())
    {
        const System::LongInt chunkSize = 16384;
        std::vector<char> chunk(static_cast<size_t>(chunkSize), 0);
        while (true)
        {
            const System::LongInt bytesRead = reader->GetText(totalBytes, chunk.data(), chunkSize);
            if (bytesRead <= 0)
            {
                break;
            }
            totalBytes += bytesRead;
            if (bytesRead < chunkSize)
            {
                break;
            }
        }
        reader = nullptr;
    }

    const System::UTF8String utf8Text(NormalizeToCRLF(ANewContent));

    Toolsapi::_di_IOTAEditWriter writer = sourceEditor->CreateUndoableWriter();
    if (!writer)
    {
        AOutError = L"Failed to create undoable IOTAEditWriter for: " + AFilePath;
        return false;
    }

    if (totalBytes > 0)
    {
        writer->DeleteTo(totalBytes);
    }
    if (!utf8Text.IsEmpty())
    {
        writer->Insert(utf8Text);
    }
    writer = nullptr;

    if (sourceEditor->GetEditViewCount() > 0)
    {
        if (Toolsapi::_di_IOTAEditView view = sourceEditor->GetEditView(0))
        {
            view->Paint();
        }
    }

    return true;
}
//---------------------------------------------------------------------------

bool __fastcall TEditorHelper::ReplaceLineRange(
    const System::UnicodeString& AFilePath,
    int AStartLine,
    int AEndLine,
    const System::UnicodeString& ANewFragment,
    System::UnicodeString& AOutError)
{
    AOutError = L"";

    Toolsapi::_di_IOTASourceEditor sourceEditor = GetSourceEditorForFile(AFilePath);
    if (!sourceEditor && Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAModuleServices moduleServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAModuleServices),
                reinterpret_cast<void**>(&moduleServices)) == S_OK &&
            moduleServices)
        {
            if (moduleServices->OpenModule(AFilePath))
            {
                sourceEditor = GetSourceEditorForFile(AFilePath);
            }
        }
    }

    if (!sourceEditor)
    {
        AOutError = L"Could not open source editor for: " + AFilePath;
        return false;
    }

    Toolsapi::_di_IOTAEditBuffer editBuffer;
    if (sourceEditor->QueryInterface(
            __uuidof(Toolsapi::IOTAEditBuffer),
            reinterpret_cast<void**>(&editBuffer)) == S_OK &&
        editBuffer && editBuffer->GetIsReadOnly())
    {
        AOutError = L"Target buffer is read-only: " + AFilePath;
        return false;
    }

    std::string rawBytes;
    if (Toolsapi::_di_IOTAEditReader reader = sourceEditor->CreateReader())
    {
        const System::LongInt chunkSize = 16384;
        std::vector<char> chunk(static_cast<size_t>(chunkSize), 0);
        System::LongInt pos = 0;
        while (true)
        {
            const System::LongInt bytesRead = reader->GetText(pos, chunk.data(), chunkSize);
            if (bytesRead <= 0)
            {
                break;
            }
            rawBytes.append(chunk.data(), static_cast<size_t>(bytesRead));
            pos += bytesRead;
            if (bytesRead < chunkSize)
            {
                break;
            }
        }
        reader = nullptr;
    }

    size_t contentStartOffset = 0;
    if (rawBytes.size() >= 3 &&
        static_cast<unsigned char>(rawBytes[0]) == 0xEF &&
        static_cast<unsigned char>(rawBytes[1]) == 0xBB &&
        static_cast<unsigned char>(rawBytes[2]) == 0xBF)
    {
        contentStartOffset = 3;
    }

    struct TByteLineSpan
    {
        size_t Start;
        size_t ContentEnd;
        bool HasEol;
    };
    std::vector<TByteLineSpan> spans;
    size_t curStart = contentStartOffset;
    const size_t totalSize = rawBytes.size();

    for (size_t i = contentStartOffset; i < totalSize; ++i)
    {
        const char ch = rawBytes[i];
        if (ch == '\r' || ch == '\n')
        {
            spans.push_back(TByteLineSpan{curStart, i, true});
            if (ch == '\r' && (i + 1) < totalSize && rawBytes[i + 1] == '\n')
            {
                ++i;
            }
            curStart = i + 1;
        }
    }
    if (curStart <= totalSize)
    {
        spans.push_back(TByteLineSpan{curStart, totalSize, false});
    }

    if (spans.empty())
    {
        return ReplaceEntireBuffer(AFilePath, ANewFragment, AOutError);
    }

    const int maxLine = static_cast<int>(spans.size());
    const int safeStart = std::max(1, std::min(AStartLine, maxLine));
    const int safeEnd = std::max(safeStart, std::min(AEndLine, maxLine));

    const System::LongInt startBytePos =
        static_cast<System::LongInt>(spans[static_cast<size_t>(safeStart - 1)].Start);
    const System::LongInt endBytePos =
        static_cast<System::LongInt>(spans[static_cast<size_t>(safeEnd - 1)].ContentEnd);

    System::UnicodeString normalized = NormalizeToCRLF(ANewFragment);
    if (spans[static_cast<size_t>(safeEnd - 1)].HasEol &&
        normalized.Length() >= 2 &&
        normalized[normalized.Length() - 1] == L'\r' &&
        normalized[normalized.Length()] == L'\n')
    {
        normalized = normalized.SubString(1, normalized.Length() - 2);
    }
    const System::UTF8String utf8Text(normalized);

    Toolsapi::_di_IOTAEditWriter writer = sourceEditor->CreateUndoableWriter();
    if (!writer)
    {
        AOutError = L"Failed to create undoable IOTAEditWriter for: " + AFilePath;
        return false;
    }

    if (startBytePos > 0)
    {
        writer->CopyTo(startBytePos);
    }
    if (endBytePos > startBytePos)
    {
        writer->DeleteTo(endBytePos);
    }
    if (!utf8Text.IsEmpty())
    {
        writer->Insert(utf8Text);
    }
    writer = nullptr;

    if (sourceEditor->GetEditViewCount() > 0)
    {
        if (Toolsapi::_di_IOTAEditView view = sourceEditor->GetEditView(0))
        {
            Toolsapi::TOTAEditPos targetPos{};
            targetPos.Line = safeStart;
            targetPos.Col = 1;
            view->SetCursorPos(targetPos);
            view->MoveViewToCursor();
            view->Paint();
        }
    }

    return true;
}
//---------------------------------------------------------------------------
