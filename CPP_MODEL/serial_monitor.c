#include "serial_monitor.h"
#include "ps2_sim.h"

#include <commctrl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

enum {
    SEND = 100, SERIAL_INPUT, INPUT_MODE, LINE_ENDING, BAUD, CLEAR, AUTOSCROLL,
    HEX_DISPLAY, OUTPUT, HEADING, SUBTITLE, STATE, HELP,
    OUTPUT_LIMIT = 128 * 1024
};

typedef struct {
    SERIAL_SIM *serial;
    volatile LONG *stop_requested;
    volatile LONG *vm_done;
    void (*status_text)(void *, char *, size_t);
    void *status_context;
    HWND window, input, output, heading, subtitle, state, help;
    HWND send, input_mode, line_ending, baud, clear, autoscroll, hex;
    HFONT font, mono_font, heading_font;
    HBRUSH background_brush;
    WNDPROC input_proc, output_proc;
    int dpi;
    uint8_t output_bytes[OUTPUT_LIMIT];
    size_t output_count;
    uint64_t first_output_byte;
    int output_truncated;
    ULONGLONG notice_until;
} SERIAL_MONITOR;

static LRESULT CALLBACK monitor_window_proc(HWND, UINT, WPARAM, LPARAM);
static LRESULT CALLBACK input_window_proc(HWND, UINT, WPARAM, LPARAM);
static LRESULT CALLBACK output_window_proc(HWND, UINT, WPARAM, LPARAM);

static int scale(SERIAL_MONITOR *monitor, int value)
{
    return MulDiv(value, monitor->dpi, 96);
}

static HFONT create_font(SERIAL_MONITOR *monitor, int points,
                         const wchar_t *face, int weight)
{
    return CreateFontW(-MulDiv(points, monitor->dpi, 72), 0, 0, 0, weight,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

static HWND control(SERIAL_MONITOR *monitor, const wchar_t *type,
                    const wchar_t *text, DWORD style, int id, DWORD extended_style)
{
    HWND handle = CreateWindowExW(extended_style, type, text,
        WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, monitor->window,
        (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    if(handle)
        SendMessageW(handle, WM_SETFONT, (WPARAM)monitor->font, TRUE);
    return handle;
}

static LRESULT add_choice(HWND combo, const wchar_t *text)
{
    return SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)text);
}

static void set_notice(SERIAL_MONITOR *monitor, const wchar_t *message)
{
    monitor->notice_until = GetTickCount64() + 4000;
    SetWindowTextW(monitor->help, message);
}

static int create_controls(SERIAL_MONITOR *monitor)
{
    unsigned int rates[] = {300, 1200, 2400, 4800, 9600, 19200,
                           38400, 57600, 115200, 230400, 250000, 500000, 1000000};
    SERIAL_SNAPSHOT snapshot;
    wchar_t label[64];
    int selected = -1;
    size_t i;
    LRESULT index;

    monitor->heading = control(monitor, L"STATIC", L"Serial Monitor", SS_LEFT, HEADING, 0);
    SendMessageW(monitor->heading, WM_SETFONT, (WPARAM)monitor->heading_font, TRUE);
    monitor->subtitle = control(monitor, L"STATIC",
        L"MPC-328P  /  Virtual USART0  /  8 data bits, no parity, 1 stop bit", SS_LEFT, SUBTITLE, 0);
    monitor->output = control(monitor, L"EDIT", L"", ES_MULTILINE | ES_READONLY |
        ES_AUTOVSCROLL | ES_AUTOHSCROLL | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP,
        OUTPUT, WS_EX_CLIENTEDGE);
    SendMessageW(monitor->output, WM_SETFONT, (WPARAM)monitor->mono_font, TRUE);
    SendMessageW(monitor->output, EM_SETLIMITTEXT, 1024 * 1024, 0);
    SetWindowLongPtrW(monitor->output, GWLP_USERDATA, (LONG_PTR)monitor);
    monitor->output_proc = (WNDPROC)SetWindowLongPtrW(monitor->output, GWLP_WNDPROC,
                                                    (LONG_PTR)output_window_proc);
    monitor->input = control(monitor, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP,
                             SERIAL_INPUT, WS_EX_CLIENTEDGE);
    SendMessageW(monitor->input, EM_SETLIMITTEXT, 65536, 0);
    SendMessageW(monitor->input, EM_SETCUEBANNER, TRUE,
                 (LPARAM)L"Message to the VM - press Enter to send");
    SetWindowLongPtrW(monitor->input, GWLP_USERDATA, (LONG_PTR)monitor);
    monitor->input_proc = (WNDPROC)SetWindowLongPtrW(monitor->input, GWLP_WNDPROC,
                                                   (LONG_PTR)input_window_proc);
    monitor->send = control(monitor, L"BUTTON", L"Send", BS_DEFPUSHBUTTON | WS_TABSTOP, SEND, 0);
    monitor->input_mode = control(monitor, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, INPUT_MODE, 0);
    add_choice(monitor->input_mode, L"Text (UTF-8)");
    add_choice(monitor->input_mode, L"Hex bytes");
    SendMessageW(monitor->input_mode, CB_SETCURSEL, 0, 0);
    monitor->line_ending = control(monitor, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, LINE_ENDING, 0);
    add_choice(monitor->line_ending, L"No line ending");
    add_choice(monitor->line_ending, L"Newline (LF)");
    add_choice(monitor->line_ending, L"Carriage return (CR)");
    add_choice(monitor->line_ending, L"Both (CRLF)");
    SendMessageW(monitor->line_ending, CB_SETCURSEL, 0, 0);
    monitor->baud = control(monitor, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, BAUD, 0);
    serial_get_snapshot(monitor->serial, &snapshot);
    for(i = 0; i < sizeof(rates) / sizeof(rates[0]); i++)
    {
        swprintf(label, sizeof(label) / sizeof(label[0]), L"%u baud", rates[i]);
        index = add_choice(monitor->baud, label);
        SendMessageW(monitor->baud, CB_SETITEMDATA, (WPARAM)index, rates[i]);
        if(rates[i] == snapshot.host_baud)
            selected = (int)index;
    }
    if(selected < 0)
    {
        swprintf(label, sizeof(label) / sizeof(label[0]), L"%u baud", snapshot.host_baud);
        selected = (int)add_choice(monitor->baud, label);
        SendMessageW(monitor->baud, CB_SETITEMDATA, (WPARAM)selected, snapshot.host_baud);
    }
    SendMessageW(monitor->baud, CB_SETCURSEL, (WPARAM)selected, 0);
    monitor->autoscroll = control(monitor, L"BUTTON", L"Autoscroll", BS_AUTOCHECKBOX | WS_TABSTOP, AUTOSCROLL, 0);
    SendMessageW(monitor->autoscroll, BM_SETCHECK, BST_CHECKED, 0);
    monitor->hex = control(monitor, L"BUTTON", L"Hex display", BS_AUTOCHECKBOX | WS_TABSTOP, HEX_DISPLAY, 0);
    monitor->clear = control(monitor, L"BUTTON", L"Clear output", BS_PUSHBUTTON | WS_TABSTOP, CLEAR, 0);
    monitor->state = control(monitor, L"STATIC", L"VM starting...", SS_LEFT, STATE, 0);
    monitor->help = control(monitor, L"STATIC",
        L"Send transmits to the VM. Click the output to use the PC keyboard as the PS/2 keyboard.", SS_LEFT, HELP, 0);
    if(!monitor->heading || !monitor->subtitle || !monitor->output || !monitor->input ||
       !monitor->send || !monitor->input_mode || !monitor->line_ending || !monitor->baud ||
       !monitor->autoscroll || !monitor->hex || !monitor->clear || !monitor->state || !monitor->help)
        return 0;
    return SetTimer(monitor->window, 1, 30, NULL) != 0;
}

static void place(SERIAL_MONITOR *monitor, HWND handle,
                  int x, int y, int width, int height)
{
    MoveWindow(handle, scale(monitor, x), scale(monitor, y),
               scale(monitor, width > 0 ? width : 1), scale(monitor, height > 0 ? height : 1), TRUE);
}

static void layout(SERIAL_MONITOR *monitor)
{
    RECT client;
    int width, height;
    const int margin = 18;
    GetClientRect(monitor->window, &client);
    width = MulDiv(client.right, 96, monitor->dpi);
    height = MulDiv(client.bottom, 96, monitor->dpi);
    place(monitor, monitor->heading, margin, 14, width - margin * 2, 30);
    place(monitor, monitor->subtitle, margin, 49, width - margin * 2, 22);
    place(monitor, monitor->output, margin, 80, width - margin * 2, height - 233);
    place(monitor, monitor->input, margin, height - 139, width - margin * 2 - 94, 30);
    place(monitor, monitor->send, width - margin - 84, height - 140, 84, 32);
    place(monitor, monitor->input_mode, margin, height - 97, 132, 220);
    place(monitor, monitor->line_ending, margin + 142, height - 97, 176, 220);
    place(monitor, monitor->baud, margin + 328, height - 97, 139, 290);
    place(monitor, monitor->autoscroll, margin + 480, height - 95, 100, 26);
    place(monitor, monitor->hex, margin + 588, height - 95, 112, 26);
    place(monitor, monitor->clear, width - margin - 108, height - 98, 108, 30);
    place(monitor, monitor->state, margin, height - 56, width - margin * 2, 22);
    place(monitor, monitor->help, margin, height - 30, width - margin * 2, 22);
}

static int hex_digit(wchar_t character)
{
    if(character >= L'0' && character <= L'9') return character - L'0';
    if(character >= L'a' && character <= L'f') return character - L'a' + 10;
    if(character >= L'A' && character <= L'F') return character - L'A' + 10;
    return -1;
}

static int parse_hex(const wchar_t *text, size_t length, uint8_t *bytes, size_t *count)
{
    size_t position = 0;
    *count = 0;
    while(position < length)
    {
        size_t token_start;
        if(iswspace(text[position]) || text[position] == L',')
        {
            position++;
            continue;
        }
        if(position + 1 < length && text[position] == L'0' &&
           (text[position + 1] == L'x' || text[position + 1] == L'X'))
            position += 2;
        token_start = position;
        while(position < length && !iswspace(text[position]) && text[position] != L',')
        {
            int high, low;
            if(position + 1 >= length) return 0;
            high = hex_digit(text[position]);
            low = hex_digit(text[position + 1]);
            if(high < 0 || low < 0) return 0;
            bytes[(*count)++] = (uint8_t)((high << 4) | low);
            position += 2;
        }
        if(position == token_start) return 0;
    }
    return 1;
}

static void send_input(SERIAL_MONITOR *monitor)
{
    int length = GetWindowTextLengthW(monitor->input);
    wchar_t *input = malloc(((size_t)length + 1) * sizeof(wchar_t));
    uint8_t *bytes = malloc((size_t)length * 4 + 2);
    size_t count = 0;
    LRESULT ending;
    wchar_t notice[128];
    if(!input || !bytes)
    {
        set_notice(monitor, L"Not enough memory to send this message.");
        free(input);
        free(bytes);
        return;
    }
    GetWindowTextW(monitor->input, input, length + 1);
    if(SendMessageW(monitor->input_mode, CB_GETCURSEL, 0, 0) == 1)
    {
        if(!parse_hex(input, (size_t)length, bytes, &count))
        {
            set_notice(monitor, L"Use complete hexadecimal byte pairs, for example: 00 41 7F FF.");
            free(input);
            free(bytes);
            SetFocus(monitor->input);
            return;
        }
    }
    else if(length)
        count = (size_t)WideCharToMultiByte(CP_UTF8, 0, input, length,
                                           (char *)bytes, length * 4, NULL, NULL);
    ending = SendMessageW(monitor->line_ending, CB_GETCURSEL, 0, 0);
    if(ending == 2 || ending == 3) bytes[count++] = '\r';
    if(ending == 1 || ending == 3) bytes[count++] = '\n';
    if(count)
    {
        if(serial_host_send(monitor->serial, bytes, count))
        {
            swprintf(notice, sizeof(notice) / sizeof(notice[0]),
                      L"%llu byte(s) queued for transmission to the VM.", (unsigned long long)count);
            set_notice(monitor, notice);
        }
        else
        {
            set_notice(monitor, L"The serial connection is closed or could not accept this message.");
            free(input);
            free(bytes);
            return;
        }
    }
    free(input);
    free(bytes);
    SetWindowTextW(monitor->input, L"");
    SetFocus(monitor->input);
}

static wchar_t *render_text(SERIAL_MONITOR *monitor)
{
    wchar_t *decoded, *text;
    int length = 0;
    size_t i, position = 0;
    if(monitor->output_count)
        length = MultiByteToWideChar(CP_UTF8, 0, (const char *)monitor->output_bytes,
                                     (int)monitor->output_count, NULL, 0);
    decoded = malloc(((size_t)length + 1) * sizeof(wchar_t));
    text = malloc(((size_t)length * 2 + 1) * sizeof(wchar_t));
    if(!decoded || !text)
    {
        free(decoded);
        free(text);
        return NULL;
    }
    if(length)
        MultiByteToWideChar(CP_UTF8, 0, (const char *)monitor->output_bytes,
                            (int)monitor->output_count, decoded, length);
    for(i = 0; i < (size_t)length; i++)
    {
        wchar_t c = decoded[i];
        if(c == L'\r')
        {
            text[position++] = L'\r';
            text[position++] = L'\n';
            if(i + 1 < (size_t)length && decoded[i + 1] == L'\n') i++;
        }
        else if(c == L'\n')
        {
            text[position++] = L'\r';
            text[position++] = L'\n';
        }
        else if(c == 8)
        {
            /* Backspace: the next byte overwrites the last one on this line. */
            if(position && text[position - 1] != L'\n') position--;
        }
        else if(c < 32 && c != L'\t') text[position++] = (wchar_t)(0x2400 + c);
        else if(c == 127) text[position++] = L'\x2421';
        else text[position++] = c;
    }
    text[position] = 0;
    free(decoded);
    return text;
}

static wchar_t *render_hex(SERIAL_MONITOR *monitor)
{
    static const wchar_t digits[] = L"0123456789ABCDEF";
    size_t capacity = (monitor->output_count / 16 + 1) * 96 + 1;
    wchar_t *text = malloc(capacity * sizeof(wchar_t));
    size_t position = 0, offset, column;
    if(!text) return NULL;
    for(offset = 0; offset < monitor->output_count; offset += 16)
    {
        int written = swprintf(text + position, capacity - position,
                               L"%08llX  ", (unsigned long long)(monitor->first_output_byte + offset));
        if(written < 0) { free(text); return NULL; }
        position += (size_t)written;
        for(column = 0; column < 16; column++)
        {
            if(offset + column < monitor->output_count)
            {
                uint8_t byte = monitor->output_bytes[offset + column];
                text[position++] = digits[byte >> 4];
                text[position++] = digits[byte & 15];
                text[position++] = L' ';
            }
            else
            {
                text[position++] = L' ';
                text[position++] = L' ';
                text[position++] = L' ';
            }
            if(column == 7) text[position++] = L' ';
        }
        text[position++] = L' ';
        text[position++] = L'|';
        for(column = 0; column < 16 && offset + column < monitor->output_count; column++)
        {
            uint8_t byte = monitor->output_bytes[offset + column];
            text[position++] = byte >= 32 && byte < 127 ? (wchar_t)byte : L'.';
        }
        text[position++] = L'|';
        text[position++] = L'\r';
        text[position++] = L'\n';
    }
    text[position] = 0;
    return text;
}

static void redraw_output(SERIAL_MONITOR *monitor)
{
    int autoscroll = SendMessageW(monitor->autoscroll, BM_GETCHECK, 0, 0) == BST_CHECKED;
    int hexadecimal = SendMessageW(monitor->hex, BM_GETCHECK, 0, 0) == BST_CHECKED;
    DWORD selection_start = 0, selection_end = 0;
    LRESULT first_line;
    wchar_t *text = hexadecimal ? render_hex(monitor) : render_text(monitor);
    if(!text)
    {
        set_notice(monitor, L"Not enough memory to refresh the output display.");
        return;
    }
    SendMessageW(monitor->output, EM_GETSEL, (WPARAM)&selection_start, (LPARAM)&selection_end);
    first_line = SendMessageW(monitor->output, EM_GETFIRSTVISIBLELINE, 0, 0);
    SendMessageW(monitor->output, WM_SETREDRAW, FALSE, 0);
    SetWindowTextW(monitor->output, text);
    free(text);
    if(autoscroll)
    {
        SendMessageW(monitor->output, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
        SendMessageW(monitor->output, EM_SCROLLCARET, 0, 0);
    }
    else
    {
        SendMessageW(monitor->output, EM_SETSEL, selection_start, selection_end);
        SendMessageW(monitor->output, EM_LINESCROLL, 0, first_line);
    }
    SendMessageW(monitor->output, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(monitor->output, NULL, FALSE);
}

static void append_output(SERIAL_MONITOR *monitor, const uint8_t *bytes, size_t count)
{
    if(count > OUTPUT_LIMIT - monitor->output_count)
    {
        size_t removed = count - (OUTPUT_LIMIT - monitor->output_count);
        monitor->output_truncated = 1;
        monitor->first_output_byte += removed;
        memmove(monitor->output_bytes, monitor->output_bytes + removed, monitor->output_count - removed);
        monitor->output_count -= removed;
    }
    memcpy(monitor->output_bytes + monitor->output_count, bytes, count);
    monitor->output_count += count;
}

static void poll_serial(SERIAL_MONITOR *monitor)
{
    uint8_t received[4096];
    size_t count;
    int changed = 0;
    SERIAL_SNAPSHOT snapshot;
    char status[512] = "";
    wchar_t vm_state[512], text[1024];
    while((count = serial_host_receive(monitor->serial, received, sizeof(received))) != 0)
    {
        append_output(monitor, received, count);
        changed = 1;
    }
    if(changed) redraw_output(monitor);
    serial_get_snapshot(monitor->serial, &snapshot);
    if(monitor->status_text)
        monitor->status_text(monitor->status_context, status, sizeof(status));
    status[sizeof(status) - 1] = 0;
    if(!status[0])
        strcpy(status, InterlockedCompareExchange(monitor->vm_done, 0, 0) ? "VM stopped" : "VM running");
    if(!MultiByteToWideChar(CP_UTF8, 0, status, -1, vm_state, sizeof(vm_state) / sizeof(vm_state[0])))
        wcscpy(vm_state, L"VM status unavailable");
    swprintf(text, sizeof(text) / sizeof(text[0]),
        L"%ls   |   MCU %u baud   |   RX %llu/63   |   TX %llu/63   |   Dropped RX %llu   |   Link errors %llu   |   PS/2 %ls",
        vm_state, snapshot.vm_baud, (unsigned long long)snapshot.rx_buffered,
        (unsigned long long)snapshot.tx_buffered, (unsigned long long)snapshot.rx_dropped,
        (unsigned long long)snapshot.framing_errors,
        GetFocus() != monitor->output ? L"inactive" : ps2_held_count() ? L"key held" : L"ready");
    SetWindowTextW(monitor->state, text);
    if(GetTickCount64() >= monitor->notice_until)
    {
        if(snapshot.host_baud != snapshot.vm_baud)
            SetWindowTextW(monitor->help, L"The monitor and MCU baud rates differ. Match them for reliable serial communication.");
        else if(monitor->output_truncated)
            SetWindowTextW(monitor->help, L"Showing the most recent 128 KiB of output. Hex display preserves every byte value.");
        else
            SetWindowTextW(monitor->help, L"Send transmits to the VM. Click the output to use the PC keyboard as the PS/2 keyboard.");
    }
}

static void clear_output(SERIAL_MONITOR *monitor)
{
    uint8_t bytes[4096];
    size_t count;
    monitor->first_output_byte += monitor->output_count;
    while((count = serial_host_receive(monitor->serial, bytes, sizeof(bytes))) != 0)
        monitor->first_output_byte += count;
    monitor->output_count = 0;
    monitor->output_truncated = 0;
    SetWindowTextW(monitor->output, L"");
    set_notice(monitor, L"Output cleared. The MCU receive and transmit buffers were not changed.");
}

static LRESULT handle_message(SERIAL_MONITOR *monitor, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch(message)
    {
        case WM_CREATE:
            if(!create_controls(monitor)) return -1;
            layout(monitor);
            return 0;
        case WM_SIZE:
            layout(monitor);
            return 0;
        case WM_GETMINMAXINFO:
        {
            MINMAXINFO *info = (MINMAXINFO *)lparam;
            info->ptMinTrackSize.x = scale(monitor, 920);
            info->ptMinTrackSize.y = scale(monitor, 430);
            return 0;
        }
        case WM_TIMER:
            if(wparam == 1) poll_serial(monitor);
            return 0;
        case WM_COMMAND:
            switch(LOWORD(wparam))
            {
                case SEND:
                    send_input(monitor);
                    return 0;
                case CLEAR:
                    clear_output(monitor);
                    return 0;
                case HEX_DISPLAY:
                case AUTOSCROLL:
                    redraw_output(monitor);
                    return 0;
                case BAUD:
                    if(HIWORD(wparam) == CBN_SELCHANGE)
                    {
                        LRESULT selected = SendMessageW(monitor->baud, CB_GETCURSEL, 0, 0);
                        serial_set_host_baud(monitor->serial,
                            (uint32_t)SendMessageW(monitor->baud, CB_GETITEMDATA, (WPARAM)selected, 0));
                        monitor->notice_until = 0;
                        poll_serial(monitor);
                    }
                    return 0;
            }
            break;
        case WM_CTLCOLORSTATIC:
        {
            HDC context = (HDC)wparam;
            if((HWND)lparam == monitor->output)
            {
                SetBkColor(context, RGB(255, 255, 255));
                SetTextColor(context, RGB(24, 34, 43));
                return (LRESULT)GetStockObject(WHITE_BRUSH);
            }
            SetBkMode(context, TRANSPARENT);
            SetTextColor(context, (HWND)lparam == monitor->heading ?
                          RGB(27, 49, 59) : RGB(77, 92, 103));
            return (LRESULT)monitor->background_brush;
        }
        case WM_ERASEBKGND:
        {
            RECT client;
            GetClientRect(monitor->window, &client);
            FillRect((HDC)wparam, &client, monitor->background_brush);
            return 1;
        }
        case WM_CLOSE:
            InterlockedExchange(monitor->stop_requested, 1);
            serial_close(monitor->serial);
            DestroyWindow(monitor->window);
            return 0;
        case WM_DESTROY:
            KillTimer(monitor->window, 1);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(monitor->window, message, wparam, lparam);
}

static LRESULT CALLBACK monitor_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    SERIAL_MONITOR *monitor = (SERIAL_MONITOR *)GetWindowLongPtrW(window, GWLP_USERDATA);
    if(message == WM_NCCREATE)
    {
        monitor = (SERIAL_MONITOR *)((CREATESTRUCTW *)lparam)->lpCreateParams;
        monitor->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)monitor);
    }
    return monitor ? handle_message(monitor, message, wparam, lparam) :
                     DefWindowProcW(window, message, wparam, lparam);
}

static LRESULT CALLBACK input_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    SERIAL_MONITOR *monitor = (SERIAL_MONITOR *)GetWindowLongPtrW(window, GWLP_USERDATA);
    if(message == WM_GETDLGCODE && wparam == VK_RETURN) return DLGC_WANTMESSAGE;
    if(message == WM_KEYDOWN && wparam == VK_RETURN)
    {
        SendMessageW(monitor->window, WM_COMMAND, MAKEWPARAM(SEND, BN_CLICKED), (LPARAM)window);
        return 0;
    }
    if(message == WM_CHAR && wparam == VK_RETURN) return 0;
    if(message == WM_KEYDOWN && wparam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000))
    {
        SendMessageW(window, EM_SETSEL, 0, -1);
        return 0;
    }
    return CallWindowProcW(monitor->input_proc, window, message, wparam, lparam);
}

/* While the output pane has focus, PC keys drive the model's PS/2 keyboard. */
static LRESULT CALLBACK output_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    SERIAL_MONITOR *monitor = (SERIAL_MONITOR *)GetWindowLongPtrW(window, GWLP_USERDATA);
    switch(message)
    {
        case WM_GETDLGCODE:
            return DLGC_WANTALLKEYS | DLGC_WANTCHARS | DLGC_WANTARROWS | DLGC_WANTTAB;
        case WM_LBUTTONDOWN:
            SetFocus(window);
            break;
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
        {
            int down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
            uint16_t code = ps2_from_windows_scan((unsigned)((lparam >> 16) & 0xFF),
                                                  (int)((lparam >> 24) & 1));
            if(code) ps2_set_key(code, down);
            if(message == WM_SYSKEYDOWN && wparam == VK_F4) break; /* Alt+F4 still closes. */
            return 0;
        }
        case WM_CHAR:
        case WM_SYSCHAR:
            return 0;
        case WM_KILLFOCUS:
            ps2_release_all(); /* Keys released elsewhere would otherwise stay held. */
            break;
    }
    return CallWindowProcW(monitor->output_proc, window, message, wparam, lparam);
}

int serial_monitor_run(SERIAL_SIM *serial, volatile LONG *stop_requested,
                       volatile LONG *vm_done,
                       void (*status_text)(void *, char *, size_t),
                       void *status_context, const wchar_t *title)
{
    SERIAL_MONITOR *monitor = calloc(1, sizeof(*monitor));
    WNDCLASSEXW window_class = {0};
    MSG message = {0};
    HDC screen;
    int result = 1;
    const wchar_t *error = NULL;
    if(!monitor)
    {
        InterlockedExchange(stop_requested, 1);
        serial_close(serial);
        MessageBoxW(NULL, L"Not enough memory to open the serial monitor.",
                    L"MPC-328P Serial Monitor", MB_OK | MB_ICONERROR);
        return 1;
    }
    monitor->serial = serial;
    monitor->stop_requested = stop_requested;
    monitor->vm_done = vm_done;
    monitor->status_text = status_text;
    monitor->status_context = status_context;
    SetProcessDPIAware();
    screen = GetDC(NULL);
    monitor->dpi = screen ? GetDeviceCaps(screen, LOGPIXELSX) : 96;
    if(screen) ReleaseDC(NULL, screen);
    monitor->background_brush = CreateSolidBrush(RGB(245, 247, 249));
    monitor->font = create_font(monitor, 10, L"Segoe UI", FW_NORMAL);
    monitor->mono_font = create_font(monitor, 10, L"Consolas", FW_NORMAL);
    monitor->heading_font = create_font(monitor, 16, L"Segoe UI", FW_SEMIBOLD);
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = monitor_window_proc;
    window_class.hInstance = GetModuleHandleW(NULL);
    window_class.hCursor = LoadCursor(NULL, IDC_ARROW);
    window_class.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    window_class.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    window_class.lpszClassName = L"MPC328PSerialMonitorWindow";
    if(!RegisterClassExW(&window_class) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    {
        error = L"Could not register the serial monitor window.";
        goto cleanup;
    }
    monitor->window = CreateWindowExW(WS_EX_CONTROLPARENT, window_class.lpszClassName,
        title ? title : L"MPC-328P Serial Monitor", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, scale(monitor, 1000), scale(monitor, 650),
        NULL, NULL, window_class.hInstance, monitor);
    if(!monitor->window)
    {
        error = L"Could not open the serial monitor.";
        goto cleanup;
    }
    ShowWindow(monitor->window, SW_SHOW);
    UpdateWindow(monitor->window);
    SetFocus(monitor->input);
    while((result = GetMessageW(&message, NULL, 0, 0)) > 0)
    {
        if(!IsDialogMessageW(monitor->window, &message))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    result = result == -1 ? 1 : 0;

cleanup:
    InterlockedExchange(stop_requested, 1);
    serial_close(serial);
    if(IsWindow(monitor->window)) DestroyWindow(monitor->window);
    if(error) MessageBoxW(NULL, error, L"MPC-328P Serial Monitor", MB_OK | MB_ICONERROR);
    if(monitor->font) DeleteObject(monitor->font);
    if(monitor->mono_font) DeleteObject(monitor->mono_font);
    if(monitor->heading_font) DeleteObject(monitor->heading_font);
    if(monitor->background_brush) DeleteObject(monitor->background_brush);
    free(monitor);
    return result;
}
