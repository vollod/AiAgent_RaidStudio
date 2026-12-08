//---------------------------------------------------------------------------
#pragma hdrstop

#include "AgentKeyBinding.h"
#include "AgentSettings.h"
#include <Vcl.Menus.hpp>
#include <Vcl.Dialogs.hpp>
#include <System.SysUtils.hpp>
#include <Winapi.Windows.hpp>
#include <memory>
#include <string>
//---------------------------------------------------------------------------
#pragma package(smart_init)
//---------------------------------------------------------------------------

namespace
{
    System::UnicodeString __fastcall StripInlineThinkTags(const System::UnicodeString& AText)
    {
        const std::wstring lower = System::Sysutils::LowerCase(AText).c_str();
        const std::wstring orig = AText.c_str();
        std::wstring out;
        out.reserve(orig.size());

        size_t pos = 0;
        while (pos < orig.size())
        {
            const size_t openPos = lower.find(L"<think>", pos);
            if (openPos == std::wstring::npos)
            {
                out.append(orig, pos, orig.size() - pos);
                break;
            }
            if (openPos > pos)
            {
                out.append(orig, pos, openPos - pos);
            }
            const size_t closePos = lower.find(L"</think>", openPos + 7);
            if (closePos == std::wstring::npos)
            {
                break;
            }
            pos = closePos + 8;
        }
        return System::UnicodeString(out.c_str(), static_cast<int>(out.size()));
    }
}
//---------------------------------------------------------------------------

__fastcall TInlinePromptDialog::TInlinePromptDialog(
    System::Classes::TComponent* AOwner,
    const TEditorContext& AContext)
    : Vcl::Forms::TForm(AOwner, 0)
    , FContext(AContext)
    , FHeaderLabel(nullptr)
    , FStatusLabel(nullptr)
    , FPromptMemo(nullptr)
    , FOutputMemo(nullptr)
    , FContextPreviewMemo(nullptr)
    , FAskAiButton(nullptr)
    , FStopButton(nullptr)
    , FApplyButton(nullptr)
    , FSendToChatButton(nullptr)
    , FCancelButton(nullptr)
    , FSendToChatRequested(false)
    , FIsGenerating(false)
    , FLLMClient(new TAgentLLMClient())
    , FAliveFlag(std::make_shared<std::atomic<bool>>(true))
{
    BuildLayout();
    UpdateControlStates();
}
//---------------------------------------------------------------------------

__fastcall TInlinePromptDialog::~TInlinePromptDialog()
{
    if (FAliveFlag)
    {
        FAliveFlag->store(false);
    }
    FActiveCancelToken.Cancel();
    if (FLLMClient)
    {
        FLLMClient->CancelActive();
    }
}
//---------------------------------------------------------------------------

void __fastcall TInlinePromptDialog::BuildLayout()
{
    Caption = L"C++ AI Agent - Inline Code (Alt+I)";
    BorderStyle = Vcl::Forms::TFormBorderStyle::bsSizeable;
    Position = Vcl::Forms::TPosition::poScreenCenter;
    ClientWidth = 700;
    ClientHeight = 540;
    Constraints->MinWidth = 560;
    Constraints->MinHeight = 440;

    const System::UnicodeString fileTitle = FContext.FilePath.IsEmpty()
        ? L"<unnamed>"
        : System::Sysutils::ExtractFileName(FContext.FilePath);
    const System::UnicodeString modeDesc = FContext.HasSelection
        ? (L"Selection (" + System::Sysutils::IntToStr(FContext.SelectedText.Length()) + L" chars) - will replace")
        : L"Cursor position - will insert";

    FHeaderLabel = new Vcl::Stdctrls::TLabel(this);
    FHeaderLabel->Parent = this;
    FHeaderLabel->Left = 16;
    FHeaderLabel->Top = 12;
    FHeaderLabel->Width = 668;
    FHeaderLabel->Anchors = Vcl::Controls::TAnchors()
        << Vcl::Controls::TAnchorKind::akLeft
        << Vcl::Controls::TAnchorKind::akTop
        << Vcl::Controls::TAnchorKind::akRight;
    FHeaderLabel->Caption =
        fileTitle + L"  |  Line " + System::Sysutils::IntToStr(FContext.CursorLine) +
        L", Col " + System::Sysutils::IntToStr(FContext.CursorColumn) +
        L"  |  " + modeDesc;

    Vcl::Stdctrls::TLabel* inputLbl = new Vcl::Stdctrls::TLabel(this);
    inputLbl->Parent = this;
    inputLbl->Left = 16;
    inputLbl->Top = 36;
    inputLbl->Caption = L"Instruction for AI (Ctrl+Enter to generate):";

    FPromptMemo = new Vcl::Stdctrls::TMemo(this);
    FPromptMemo->Parent = this;
    FPromptMemo->Left = 16;
    FPromptMemo->Top = 56;
    FPromptMemo->Width = 668;
    FPromptMemo->Height = 76;
    FPromptMemo->Anchors = Vcl::Controls::TAnchors()
        << Vcl::Controls::TAnchorKind::akLeft
        << Vcl::Controls::TAnchorKind::akTop
        << Vcl::Controls::TAnchorKind::akRight;
    FPromptMemo->ScrollBars = System::Uitypes::TScrollStyle::ssVertical;
    FPromptMemo->WordWrap = true;
    FPromptMemo->Font->Name = L"Segoe UI";
    FPromptMemo->Font->Size = 10;
    FPromptMemo->OnKeyDown = OnPromptKeyDown;
    FPromptMemo->Text = FContext.HasSelection
        ? L"Refactor or improve the selected C++ code"
        : L"Write C++ code for this cursor position";

    Vcl::Stdctrls::TLabel* outLbl = new Vcl::Stdctrls::TLabel(this);
    outLbl->Parent = this;
    outLbl->Left = 16;
    outLbl->Top = 140;
    outLbl->Caption = L"Code to insert / replace (AI output or manual UTF-8 edit):";

    FOutputMemo = new Vcl::Stdctrls::TMemo(this);
    FOutputMemo->Parent = this;
    FOutputMemo->Left = 16;
    FOutputMemo->Top = 160;
    FOutputMemo->Width = 668;
    FOutputMemo->Height = 144;
    FOutputMemo->Anchors = Vcl::Controls::TAnchors()
        << Vcl::Controls::TAnchorKind::akLeft
        << Vcl::Controls::TAnchorKind::akTop
        << Vcl::Controls::TAnchorKind::akRight;
    FOutputMemo->ScrollBars = System::Uitypes::TScrollStyle::ssBoth;
    FOutputMemo->WordWrap = false;
    FOutputMemo->Font->Name = L"Consolas";
    FOutputMemo->Font->Size = 10;
    FOutputMemo->Text = FContext.HasSelection ? FContext.SelectedText : L"";

    Vcl::Stdctrls::TLabel* previewLbl = new Vcl::Stdctrls::TLabel(this);
    previewLbl->Parent = this;
    previewLbl->Left = 16;
    previewLbl->Top = 312;
    previewLbl->Caption =
        L"Captured context (50 lines before / 20 lines after cursor, total lines: " +
        System::Sysutils::IntToStr(FContext.TotalLines) + L"):";

    FContextPreviewMemo = new Vcl::Stdctrls::TMemo(this);
    FContextPreviewMemo->Parent = this;
    FContextPreviewMemo->Left = 16;
    FContextPreviewMemo->Top = 332;
    FContextPreviewMemo->Width = 668;
    FContextPreviewMemo->Height = 128;
    FContextPreviewMemo->Anchors = Vcl::Controls::TAnchors()
        << Vcl::Controls::TAnchorKind::akLeft
        << Vcl::Controls::TAnchorKind::akTop
        << Vcl::Controls::TAnchorKind::akRight
        << Vcl::Controls::TAnchorKind::akBottom;
    FContextPreviewMemo->ReadOnly = true;
    FContextPreviewMemo->ScrollBars = System::Uitypes::TScrollStyle::ssBoth;
    FContextPreviewMemo->WordWrap = false;
    FContextPreviewMemo->Font->Name = L"Consolas";
    FContextPreviewMemo->Font->Size = 9;
    FContextPreviewMemo->Text = FContext.SurroundingSnippet;

    FStatusLabel = new Vcl::Stdctrls::TLabel(this);
    FStatusLabel->Parent = this;
    FStatusLabel->Left = 16;
    FStatusLabel->Top = 468;
    FStatusLabel->Width = 668;
    FStatusLabel->Anchors = Vcl::Controls::TAnchors()
        << Vcl::Controls::TAnchorKind::akLeft
        << Vcl::Controls::TAnchorKind::akRight
        << Vcl::Controls::TAnchorKind::akBottom;
    FStatusLabel->Caption = L"Ready (Ctrl+Enter to ask AI, or edit Code box directly).";

    FAskAiButton = new Vcl::Stdctrls::TButton(this);
    FAskAiButton->Parent = this;
    FAskAiButton->Left = 16;
    FAskAiButton->Top = 496;
    FAskAiButton->Width = 104;
    FAskAiButton->Height = 30;
    FAskAiButton->Anchors = Vcl::Controls::TAnchors()
        << Vcl::Controls::TAnchorKind::akLeft
        << Vcl::Controls::TAnchorKind::akBottom;
    FAskAiButton->Caption = L"Ask AI";
    FAskAiButton->OnClick = OnAskAiClick;

    FStopButton = new Vcl::Stdctrls::TButton(this);
    FStopButton->Parent = this;
    FStopButton->Left = 126;
    FStopButton->Top = 496;
    FStopButton->Width = 68;
    FStopButton->Height = 30;
    FStopButton->Anchors = Vcl::Controls::TAnchors()
        << Vcl::Controls::TAnchorKind::akLeft
        << Vcl::Controls::TAnchorKind::akBottom;
    FStopButton->Caption = L"Stop";
    FStopButton->OnClick = OnStopClick;

    FSendToChatButton = new Vcl::Stdctrls::TButton(this);
    FSendToChatButton->Parent = this;
    FSendToChatButton->Left = 202;
    FSendToChatButton->Top = 496;
    FSendToChatButton->Width = 140;
    FSendToChatButton->Height = 30;
    FSendToChatButton->Anchors = Vcl::Controls::TAnchors()
        << Vcl::Controls::TAnchorKind::akLeft
        << Vcl::Controls::TAnchorKind::akBottom;
    FSendToChatButton->Caption = L"Send Context to Chat";
    FSendToChatButton->OnClick = OnSendToChatClick;

    FApplyButton = new Vcl::Stdctrls::TButton(this);
    FApplyButton->Parent = this;
    FApplyButton->Left = 434;
    FApplyButton->Top = 496;
    FApplyButton->Width = 160;
    FApplyButton->Height = 30;
    FApplyButton->Anchors = Vcl::Controls::TAnchors()
        << Vcl::Controls::TAnchorKind::akRight
        << Vcl::Controls::TAnchorKind::akBottom;
    FApplyButton->Caption = FContext.HasSelection ? L"Replace Selection" : L"Insert at Cursor";
    FApplyButton->OnClick = OnApplyClick;

    FCancelButton = new Vcl::Stdctrls::TButton(this);
    FCancelButton->Parent = this;
    FCancelButton->Left = 602;
    FCancelButton->Top = 496;
    FCancelButton->Width = 82;
    FCancelButton->Height = 30;
    FCancelButton->Anchors = Vcl::Controls::TAnchors()
        << Vcl::Controls::TAnchorKind::akRight
        << Vcl::Controls::TAnchorKind::akBottom;
    FCancelButton->Caption = L"Cancel";
    FCancelButton->Cancel = true;
    FCancelButton->ModalResult = mrCancel;

    if (Toolsapi::BorlandIDEServices)
    {
        Toolsapi::_di_IOTAIDEThemingServices themeServices;
        if (Toolsapi::BorlandIDEServices->QueryInterface(
                __uuidof(Toolsapi::IOTAIDEThemingServices),
                reinterpret_cast<void**>(&themeServices)) == S_OK &&
            themeServices)
        {
            themeServices->ApplyTheme(this);
        }
    }

    ActiveControl = FPromptMemo;
}
//---------------------------------------------------------------------------

void __fastcall TInlinePromptDialog::UpdateControlStates()
{
    if (FAskAiButton != nullptr) FAskAiButton->Enabled = !FIsGenerating;
    if (FStopButton != nullptr) FStopButton->Enabled = FIsGenerating;
    if (FApplyButton != nullptr) FApplyButton->Enabled = !FIsGenerating;
    if (FSendToChatButton != nullptr) FSendToChatButton->Enabled = !FIsGenerating;
}
//---------------------------------------------------------------------------

void __fastcall TInlinePromptDialog::StartAiGeneration()
{
    if (FIsGenerating || !FLLMClient || FPromptMemo == nullptr || FOutputMemo == nullptr)
    {
        return;
    }

    const System::UnicodeString instruction = FPromptMemo->Text.Trim();
    if (instruction.IsEmpty())
    {
        return;
    }

    const TAgentSettings settings = TAgentSettingsStore::Load();
    if (settings.ServerUrl.Trim().IsEmpty() || settings.ModelName.Trim().IsEmpty())
    {
        FStatusLabel->Caption = L"Configure Server URL and Model Name in Settings first.";
        return;
    }

    TLLMRequest req;
    req.ServerUrl = settings.ServerUrl;
    req.ModelName = settings.ModelName;
    req.ApiKey = settings.ApiKey;
    req.TimeoutMs = settings.TimeoutMs;
    req.Temperature = 0.15;
    req.Stream = true;
    req.ReasoningEffort = settings.ReasoningEffort;

    TLLMMessage sysMsg;
    sysMsg.Role = L"system";
    sysMsg.Content =
        L"You are an expert C++Builder 13.2 Win64 Clang engineer. "
        L"Return ONLY the C++ code to insert or replace at the cursor (no prose explanations).";
    req.Messages.push_back(sysMsg);

    System::UnicodeString userPrompt =
        L"File: " + FContext.FilePath +
        L" (line " + System::Sysutils::IntToStr(FContext.CursorLine) + L")\r\n" +
        L"Instruction: " + instruction + L"\r\n\r\n";

    if (FContext.HasSelection)
    {
        userPrompt += L"Selected code to replace:\r\n" + FContext.SelectedText + L"\r\n\r\n";
    }
    userPrompt += L"Surrounding code context:\r\n" + FContext.SurroundingSnippet;

    TLLMMessage userMsg;
    userMsg.Role = L"user";
    userMsg.Content = userPrompt;
    req.Messages.push_back(userMsg);

    FIsGenerating = true;
    FOutputMemo->Clear();
    FStatusLabel->Caption = L"Generating from " + settings.ModelName + L"...";
    UpdateControlStates();

    std::shared_ptr<int> reasoningChars = std::make_shared<int>(0);
    std::shared_ptr<unsigned __int64> lastReasoningTick = std::make_shared<unsigned __int64>(0);

    TLLMCallbacks callbacks;
    callbacks.OnReasoningDelta = [this, reasoningChars, lastReasoningTick](const System::UnicodeString& deltaReasoning) {
        if (FStatusLabel == nullptr || deltaReasoning.IsEmpty()) return;
        *reasoningChars += deltaReasoning.Length();
        const unsigned __int64 now = GetTickCount64();
        if (*lastReasoningTick == 0 || (now - *lastReasoningTick) >= 250)
        {
            *lastReasoningTick = now;
            FStatusLabel->Caption =
                L"Reasoning (" + System::Sysutils::IntToStr(*reasoningChars) + L" ch)...";
        }
    };

    callbacks.OnTextDelta = [this](const System::UnicodeString& delta) {
        if (FOutputMemo == nullptr) return;
        System::UnicodeString normalized = System::Sysutils::StringReplace(
            delta, L"\r\n", L"\n",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
        normalized = System::Sysutils::StringReplace(
            normalized, L"\n", L"\r\n",
            System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
        FOutputMemo->SelStart = FOutputMemo->GetTextLen();
        FOutputMemo->SelLength = 0;
        FOutputMemo->SelText = normalized;
        SendMessage(FOutputMemo->Handle, WM_VSCROLL, SB_BOTTOM, 0);
    };

    callbacks.OnError = [this](const System::UnicodeString& err) {
        if (FStatusLabel != nullptr)
        {
            FStatusLabel->Caption = L"Error: " + err;
        }
    };

    callbacks.OnCompleted = [this](const TLLMResponse& resp) {
        FIsGenerating = false;
        UpdateControlStates();

        if (resp.Cancelled)
        {
            if (FStatusLabel != nullptr) FStatusLabel->Caption = L"Cancelled by user.";
            return;
        }

        if (resp.Success)
        {
            const System::UnicodeString rawCode =
                resp.Content.IsEmpty() ? FOutputMemo->Text : resp.Content;
            const System::UnicodeString withoutThink = StripInlineThinkTags(rawCode);
            System::UnicodeString cleanCode = TAgentLLMClient::StripMarkdownCodeFences(withoutThink);
            cleanCode = System::Sysutils::StringReplace(
                cleanCode, L"\r\n", L"\n",
                System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
            cleanCode = System::Sysutils::StringReplace(
                cleanCode, L"\n", L"\r\n",
                System::Sysutils::TReplaceFlags() << System::Sysutils::rfReplaceAll);
            FOutputMemo->Text = cleanCode;
            if (FStatusLabel != nullptr)
            {
                FStatusLabel->Caption = L"Done. Review code and click Insert/Replace.";
            }
        }
    };

    FActiveCancelToken = FLLMClient->SendChatCompletionAsync(req, callbacks, FAliveFlag);
}
//---------------------------------------------------------------------------

void __fastcall TInlinePromptDialog::StopAiGeneration()
{
    if (!FIsGenerating)
    {
        return;
    }

    FActiveCancelToken.Cancel();
    if (FLLMClient)
    {
        FLLMClient->CancelActive();
    }
    if (FStatusLabel != nullptr)
    {
        FStatusLabel->Caption = L"Cancelling...";
    }
}
//---------------------------------------------------------------------------

void __fastcall TInlinePromptDialog::OnAskAiClick(System::TObject* /*Sender*/)
{
    StartAiGeneration();
}
//---------------------------------------------------------------------------

void __fastcall TInlinePromptDialog::OnStopClick(System::TObject* /*Sender*/)
{
    StopAiGeneration();
}
//---------------------------------------------------------------------------

void __fastcall TInlinePromptDialog::OnApplyClick(System::TObject* /*Sender*/)
{
    FSendToChatRequested = false;
    ModalResult = mrOk;
}
//---------------------------------------------------------------------------

void __fastcall TInlinePromptDialog::OnSendToChatClick(System::TObject* /*Sender*/)
{
    FSendToChatRequested = true;
    ModalResult = mrOk;
}
//---------------------------------------------------------------------------

void __fastcall TInlinePromptDialog::OnPromptKeyDown(
    System::TObject* /*Sender*/,
    System::Word& Key,
    System::Classes::TShiftState Shift)
{
    if (Key == VK_RETURN && Shift.Contains(System::Classes::ssCtrl))
    {
        Key = 0;
        StartAiGeneration();
    }
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TInlinePromptDialog::GetPromptOrCodeText() const
{
    if (FOutputMemo != nullptr && !FOutputMemo->Text.Trim().IsEmpty())
    {
        return FOutputMemo->Text;
    }
    return (FPromptMemo != nullptr) ? FPromptMemo->Text : L"";
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TInlinePromptDialog::GetInstructionText() const
{
    return (FPromptMemo != nullptr) ? FPromptMemo->Text : L"";
}
//---------------------------------------------------------------------------

bool __fastcall TInlinePromptDialog::IsSendToChatRequested() const
{
    return FSendToChatRequested;
}
//---------------------------------------------------------------------------

__fastcall TAgentKeyBinding::TAgentKeyBinding(TSendToChatCallback ASendToChatCallback)
    : Toolsapi::TNotifierObject()
    , FSendToChatCallback(ASendToChatCallback)
{
}
//---------------------------------------------------------------------------

__fastcall TAgentKeyBinding::~TAgentKeyBinding()
{
}
//---------------------------------------------------------------------------

HRESULT __stdcall TAgentKeyBinding::QueryInterface(const GUID& IID, void** Obj)
{
    if (Obj == nullptr)
    {
        return E_POINTER;
    }

    *Obj = nullptr;

    if (IsEqualGUID(IID, __uuidof(Toolsapi::IOTAKeyboardBinding)))
    {
        *Obj = static_cast<Toolsapi::IOTAKeyboardBinding*>(this);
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
        *Obj = static_cast<System::IInterface*>(static_cast<Toolsapi::IOTAKeyboardBinding*>(this));
        AddRef();
        return S_OK;
    }

    return Toolsapi::TNotifierObject::QueryInterface(IID, Obj);
}
//---------------------------------------------------------------------------

ULONG __stdcall TAgentKeyBinding::AddRef()
{
    return static_cast<ULONG>(Toolsapi::TNotifierObject::_AddRef());
}
//---------------------------------------------------------------------------

ULONG __stdcall TAgentKeyBinding::Release()
{
    return static_cast<ULONG>(Toolsapi::TNotifierObject::_Release());
}
//---------------------------------------------------------------------------

void __fastcall TAgentKeyBinding::AfterSave()
{
    Toolsapi::TNotifierObject::AfterSave();
}
//---------------------------------------------------------------------------

void __fastcall TAgentKeyBinding::BeforeSave()
{
    Toolsapi::TNotifierObject::BeforeSave();
}
//---------------------------------------------------------------------------

void __fastcall TAgentKeyBinding::Destroyed()
{
    FSendToChatCallback = nullptr;
    Toolsapi::TNotifierObject::Destroyed();
}
//---------------------------------------------------------------------------

void __fastcall TAgentKeyBinding::Modified()
{
    Toolsapi::TNotifierObject::Modified();
}
//---------------------------------------------------------------------------

Toolsapi::TBindingType __fastcall TAgentKeyBinding::GetBindingType()
{
    // Строго btPartial, чтобы не затирать стандартные клавиши редактора IDE
    return Toolsapi::TBindingType::btPartial;
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TAgentKeyBinding::GetDisplayName()
{
    return L"C++ AI Agent Key Bindings";
}
//---------------------------------------------------------------------------

System::UnicodeString __fastcall TAgentKeyBinding::GetName()
{
    return L"CppAgentPlugin.KeyBinding";
}
//---------------------------------------------------------------------------

void __fastcall TAgentKeyBinding::BindKeyboard(const Toolsapi::_di_IOTAKeyBindingServices BindingServices)
{
    if (!BindingServices)
    {
        return;
    }

    const System::Classes::TShortCut altI[1] = {
        Vcl::Menus::ShortCut(L'I', System::Classes::TShiftState() << System::Classes::ssAlt)
    };
    BindingServices->AddKeyBinding(altI, 0, OnInlineCodeKeyProc, nullptr, 0);

    const System::Classes::TShortCut ctrlAltI[1] = {
        Vcl::Menus::ShortCut(L'I',
            System::Classes::TShiftState() << System::Classes::ssCtrl << System::Classes::ssAlt)
    };
    BindingServices->AddKeyBinding(ctrlAltI, 0, OnInlineCodeKeyProc, nullptr, 0);
}
//---------------------------------------------------------------------------

void __fastcall TAgentKeyBinding::OnInlineCodeKeyProc(
    const Toolsapi::_di_IOTAKeyContext /*Context*/,
    System::Classes::TShortCut /*KeyCode*/,
    Toolsapi::TKeyBindingResult& BindingResult)
{
    BindingResult = Toolsapi::TKeyBindingResult::krHandled;

    const TEditorContext ctx = TEditorHelper::CaptureActiveContext(50, 20);
    if (!ctx.IsValid)
    {
        LogBindingMessage(L"[CppAgentPlugin] Alt+I: no active source editor found.");
        return;
    }

    std::unique_ptr<TInlinePromptDialog> dlg(new TInlinePromptDialog(nullptr, ctx));
    if (dlg->ShowModal() != mrOk)
    {
        return;
    }

    if (dlg->IsSendToChatRequested())
    {
        if (FSendToChatCallback)
        {
            FSendToChatCallback(ctx, dlg->GetInstructionText());
        }
        return;
    }

    const System::UnicodeString text = dlg->GetPromptOrCodeText();
    System::UnicodeString errorText;
    if (TEditorHelper::InsertOrReplaceAtCursor(text, errorText))
    {
        LogBindingMessage(
            L"[CppAgentPlugin] Inline edit applied to " +
            System::Sysutils::ExtractFileName(ctx.FilePath) +
            L" at line " + System::Sysutils::IntToStr(ctx.CursorLine) +
            L" (Undo supported via Ctrl+Z).");
    }
    else
    {
        LogBindingMessage(L"[CppAgentPlugin] Inline edit failed: " + errorText);
        Vcl::Dialogs::MessageDlg(
            errorText,
            Vcl::Dialogs::TMsgDlgType::mtError,
            Vcl::Dialogs::TMsgDlgButtons() << Vcl::Dialogs::TMsgDlgBtn::mbOK,
            0);
    }
}
//---------------------------------------------------------------------------

void __fastcall TAgentKeyBinding::LogBindingMessage(const System::UnicodeString& AText)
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
    }
}
//---------------------------------------------------------------------------
