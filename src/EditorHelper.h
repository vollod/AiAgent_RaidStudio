//---------------------------------------------------------------------------
#ifndef EditorHelperH
#define EditorHelperH
//---------------------------------------------------------------------------
#include <System.Classes.hpp>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"
#include <ToolsAPI.hpp>
#pragma clang diagnostic pop
//---------------------------------------------------------------------------

struct TEditorContext
{
    bool IsValid;
    System::UnicodeString FilePath;
    int CursorLine;
    int CursorColumn;
    int TotalLines;
    bool HasSelection;
    System::UnicodeString SelectedText;
    System::UnicodeString BeforeCursorText;
    System::UnicodeString AfterCursorText;
    System::UnicodeString SurroundingSnippet;

    TEditorContext();
};

class TEditorHelper
{
public:
    static bool __fastcall IsDfmFilePath(const System::UnicodeString& AFilePath);

    static Toolsapi::_di_IOTAEditView __fastcall GetActiveEditView();
    static Toolsapi::_di_IOTASourceEditor __fastcall GetSourceEditorForFile(const System::UnicodeString& AFilePath);

    static bool __fastcall ReadSourceEditorUtf8(const Toolsapi::_di_IOTASourceEditor& ASourceEditor,
                                                 System::UnicodeString& AOutText);
    static bool __fastcall ReadFileOrBuffer(const System::UnicodeString& AFilePath,
                                            System::UnicodeString& AOutText,
                                            bool& AFromOpenBuffer);

    static System::UnicodeString __fastcall ExtractLineWindow(const System::UnicodeString& AText,
                                                              int ACenterLine,
                                                              int ALinesBefore,
                                                              int ALinesAfter,
                                                              int& AOutTotalLines,
                                                              System::UnicodeString* AOutBeforeText = nullptr,
                                                              System::UnicodeString* AOutAfterText = nullptr);
    static System::UnicodeString __fastcall ExtractLineWindowWithBounds(const System::UnicodeString& AText,
                                                                        int ACenterLine,
                                                                        int ALinesBefore,
                                                                        int ALinesAfter,
                                                                        int& AOutStartLine,
                                                                        int& AOutEndLine,
                                                                        int& AOutTotalLines,
                                                                        System::UnicodeString* AOutRawSlice = nullptr);
    static System::UnicodeString __fastcall BuildLineDiff(const System::UnicodeString& AOldText,
                                                          const System::UnicodeString& ANewText,
                                                          int AStartLine = 1,
                                                          int AMaxOutputLines = 120);

    static TEditorContext __fastcall CaptureActiveContext(int ALinesBefore = 50, int ALinesAfter = 20);
    static bool __fastcall InsertOrReplaceAtCursor(const System::UnicodeString& ANewText,
                                                     System::UnicodeString& AOutError);
    static bool __fastcall ReplaceLineRange(const System::UnicodeString& AFilePath,
                                            int AStartLine,
                                            int AEndLine,
                                            const System::UnicodeString& ANewFragment,
                                            System::UnicodeString& AOutError);
    static bool __fastcall ReplaceEntireBuffer(const System::UnicodeString& AFilePath,
                                                 const System::UnicodeString& ANewContent,
                                                 System::UnicodeString& AOutError);
};

//---------------------------------------------------------------------------
#endif
