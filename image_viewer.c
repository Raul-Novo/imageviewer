#ifndef UNICODE
#define UNICODE
#endif

#ifndef _UNICODE
#define _UNICODE
#endif

#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include <Windows.h>
#include <CommDlg.h>
#include <ShellAPI.h>
#include <Wincodec.h>
#include <Strsafe.h>

#include <stdint.h>
#include <wchar.h>

#pragma comment(lib, "User32.lib")
#pragma comment(lib, "Gdi32.lib")
#pragma comment(lib, "Comdlg32.lib")
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "Windowscodecs.lib")
#pragma comment(lib, "Msimg32.lib")
#pragma comment(lib, "Uuid.lib")

static const WCHAR app_class_name[] = L"C17NativeImageViewerWindow";
static const WCHAR app_title[] = L"C17 Image Viewer";

enum menu_id {
    menu_id_open = 1001,
    menu_id_exit = 1002
};

#define safe_release(pointer)                    \
    do {                                        \
        if ((pointer) != NULL) {                \
            (pointer)->lpVtbl->Release(pointer);\
            (pointer) = NULL;                   \
        }                                       \
    } while (0)

static IWICImagingFactory *global_wic_factory = NULL;
static HBITMAP global_bitmap = NULL;
static UINT global_image_width = 0;
static UINT global_image_height = 0;
static WCHAR global_current_path[32768];

static void show_hresult_error(HWND window, const WCHAR *action, HRESULT result)
{
    WCHAR message[2048];
    WCHAR *system_message = NULL;

    FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER |
        FORMAT_MESSAGE_FROM_SYSTEM |
        FORMAT_MESSAGE_IGNORE_INSERTS,
        NULL,
        result,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        (LPWSTR)&system_message,
        0,
        NULL
    );

    if (system_message != NULL) {
        StringCchPrintfW(
            message,
            ARRAYSIZE(message),
            L"%s failed.\n\nHRESULT: 0x%08lX\n\n%s",
            action,
            (unsigned long)result,
            system_message
        );

        LocalFree(system_message);
    } else {
        StringCchPrintfW(
            message,
            ARRAYSIZE(message),
            L"%s failed.\n\nHRESULT: 0x%08lX",
            action,
            (unsigned long)result
        );
    }

    MessageBoxW(window, message, L"Error", MB_ICONERROR | MB_OK);
}

static const WCHAR *get_file_name_only(const WCHAR *path)
{
    const WCHAR *last_backslash = wcsrchr(path, L'\\');
    const WCHAR *last_slash = wcsrchr(path, L'/');

    const WCHAR *last_separator = last_backslash;

    if (last_slash != NULL &&
        (last_separator == NULL || last_slash > last_separator)) {
        last_separator = last_slash;
    }

    return last_separator ? last_separator + 1 : path;
}

static void update_window_title(HWND window)
{
    WCHAR title[1024];

    if (global_current_path[0] != L'\0') {
        StringCchPrintfW(
            title,
            ARRAYSIZE(title),
            L"%s — %ux%u — %s",
            get_file_name_only(global_current_path),
            global_image_width,
            global_image_height,
            app_title
        );
    } else {
        StringCchCopyW(title, ARRAYSIZE(title), app_title);
    }

    SetWindowTextW(window, title);
}

static HRESULT load_bitmap_with_wic(
    const WCHAR *path,
    HBITMAP *out_bitmap,
    UINT *out_width,
    UINT *out_height
)
{
    if (global_wic_factory == NULL) {
        return E_FAIL;
    }

    HRESULT result = S_OK;

    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *converter = NULL;

    *out_bitmap = NULL;
    *out_width = 0;
    *out_height = 0;

    result = IWICImagingFactory_CreateDecoderFromFilename(
        global_wic_factory,
        path,
        NULL,
        GENERIC_READ,
        WICDecodeMetadataCacheOnDemand,
        &decoder
    );

    if (FAILED(result)) {
        goto cleanup;
    }

    result = IWICBitmapDecoder_GetFrame(decoder, 0, &frame);

    if (FAILED(result)) {
        goto cleanup;
    }

    result = IWICImagingFactory_CreateFormatConverter(
        global_wic_factory,
        &converter
    );

    if (FAILED(result)) {
        goto cleanup;
    }

    result = IWICFormatConverter_Initialize(
        converter,
        (IWICBitmapSource *)frame,
        &GUID_WICPixelFormat32bppPBGRA,
        WICBitmapDitherTypeNone,
        NULL,
        0.0,
        WICBitmapPaletteTypeCustom
    );

    if (FAILED(result)) {
        goto cleanup;
    }

    UINT width = 0;
    UINT height = 0;

    result = IWICFormatConverter_GetSize(converter, &width, &height);

    if (FAILED(result)) {
        goto cleanup;
    }

    if (width == 0 || height == 0) {
        result = E_INVALIDARG;
        goto cleanup;
    }

    if (width > INT32_MAX || height > INT32_MAX) {
        result = E_OUTOFMEMORY;
        goto cleanup;
    }

    if (width > UINT32_MAX / 4) {
        result = E_OUTOFMEMORY;
        goto cleanup;
    }

    UINT stride = width * 4;
    uint64_t buffer_size_64 = (uint64_t)stride * (uint64_t)height;

    if (buffer_size_64 > UINT32_MAX) {
        result = E_OUTOFMEMORY;
        goto cleanup;
    }

    UINT buffer_size = (UINT)buffer_size_64;

    BITMAPINFO bitmap_info;
    ZeroMemory(&bitmap_info, sizeof(bitmap_info));

    bitmap_info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmap_info.bmiHeader.biWidth = (LONG)width;
    bitmap_info.bmiHeader.biHeight = -(LONG)height;
    bitmap_info.bmiHeader.biPlanes = 1;
    bitmap_info.bmiHeader.biBitCount = 32;
    bitmap_info.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;

    HDC screen_device_context = GetDC(NULL);

    HBITMAP bitmap = CreateDIBSection(
        screen_device_context,
        &bitmap_info,
        DIB_RGB_COLORS,
        &bits,
        NULL,
        0
    );

    ReleaseDC(NULL, screen_device_context);

    if (bitmap == NULL || bits == NULL) {
        DWORD error = GetLastError();
        result = error ? HRESULT_FROM_WIN32(error) : E_OUTOFMEMORY;
        goto cleanup;
    }

    result = IWICFormatConverter_CopyPixels(
        converter,
        NULL,
        stride,
        buffer_size,
        (BYTE *)bits
    );

    if (FAILED(result)) {
        DeleteObject(bitmap);
        goto cleanup;
    }

    *out_bitmap = bitmap;
    *out_width = width;
    *out_height = height;

cleanup:
    safe_release(converter);
    safe_release(frame);
    safe_release(decoder);

    return result;
}

static BOOL open_image_dialog(HWND window, WCHAR *path, DWORD path_count)
{
    path[0] = L'\0';

    OPENFILENAMEW open_file_name;
    ZeroMemory(&open_file_name, sizeof(open_file_name));

    open_file_name.lStructSize = sizeof(open_file_name);
    open_file_name.hwndOwner = window;
    open_file_name.lpstrFile = path;
    open_file_name.nMaxFile = path_count;
    open_file_name.lpstrTitle = L"Open image";
    open_file_name.lpstrFilter =
        L"Image files\0"
        L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.ico;*.wdp;*.jxr\0"
        L"All files\0"
        L"*.*\0";
    open_file_name.Flags =
        OFN_FILEMUSTEXIST |
        OFN_PATHMUSTEXIST |
        OFN_EXPLORER;

    return GetOpenFileNameW(&open_file_name);
}

static void load_image_into_window(HWND window, const WCHAR *path)
{
    HBITMAP new_bitmap = NULL;
    UINT new_width = 0;
    UINT new_height = 0;

    HRESULT result = load_bitmap_with_wic(
        path,
        &new_bitmap,
        &new_width,
        &new_height
    );

    if (FAILED(result)) {
        show_hresult_error(window, L"Loading image", result);
        return;
    }

    if (global_bitmap != NULL) {
        DeleteObject(global_bitmap);
    }

    global_bitmap = new_bitmap;
    global_image_width = new_width;
    global_image_height = new_height;

    StringCchCopyW(global_current_path, ARRAYSIZE(global_current_path), path);

    update_window_title(window);
    InvalidateRect(window, NULL, TRUE);
}

static void draw_image(HWND window, HDC device_context)
{
    RECT client_rectangle;
    GetClientRect(window, &client_rectangle);

    int client_width = client_rectangle.right - client_rectangle.left;
    int client_height = client_rectangle.bottom - client_rectangle.top;

    FillRect(device_context, &client_rectangle, (HBRUSH)(COLOR_WINDOW + 1));

    if (global_bitmap == NULL ||
        global_image_width == 0 ||
        global_image_height == 0) {
        const WCHAR *text =
            L"Open an image with File → Open, Ctrl+O, or drag-and-drop.";

        SetBkMode(device_context, TRANSPARENT);

        DrawTextW(
            device_context,
            text,
            -1,
            &client_rectangle,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE
        );

        return;
    }

    double scale_x = (double)client_width / (double)global_image_width;
    double scale_y = (double)client_height / (double)global_image_height;
    double scale = scale_x < scale_y ? scale_x : scale_y;

    if (scale <= 0.0) {
        return;
    }

    int draw_width = (int)((double)global_image_width * scale);
    int draw_height = (int)((double)global_image_height * scale);

    if (draw_width < 1) {
        draw_width = 1;
    }

    if (draw_height < 1) {
        draw_height = 1;
    }

    int draw_x = (client_width - draw_width) / 2;
    int draw_y = (client_height - draw_height) / 2;

    HDC memory_device_context = CreateCompatibleDC(device_context);

    if (memory_device_context == NULL) {
        return;
    }

    HGDIOBJ old_bitmap = SelectObject(memory_device_context, global_bitmap);

    SetStretchBltMode(device_context, HALFTONE);
    SetBrushOrgEx(device_context, 0, 0, NULL);

    BLENDFUNCTION blend_function;
    blend_function.BlendOp = AC_SRC_OVER;
    blend_function.BlendFlags = 0;
    blend_function.SourceConstantAlpha = 255;
    blend_function.AlphaFormat = AC_SRC_ALPHA;

    BOOL alpha_blend_ok = AlphaBlend(
        device_context,
        draw_x,
        draw_y,
        draw_width,
        draw_height,
        memory_device_context,
        0,
        0,
        (int)global_image_width,
        (int)global_image_height,
        blend_function
    );

    if (!alpha_blend_ok) {
        StretchBlt(
            device_context,
            draw_x,
            draw_y,
            draw_width,
            draw_height,
            memory_device_context,
            0,
            0,
            (int)global_image_width,
            (int)global_image_height,
            SRCCOPY
        );
    }

    SelectObject(memory_device_context, old_bitmap);
    DeleteDC(memory_device_context);
}

static HMENU create_app_menu(void)
{
    HMENU menu_bar = CreateMenu();
    HMENU file_menu = CreatePopupMenu();

    AppendMenuW(file_menu, MF_STRING, menu_id_open, L"&Open...\tCtrl+O");
    AppendMenuW(file_menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(file_menu, MF_STRING, menu_id_exit, L"E&xit");

    AppendMenuW(menu_bar, MF_POPUP, (UINT_PTR)file_menu, L"&File");

    return menu_bar;
}

static LRESULT CALLBACK window_proc(
    HWND window,
    UINT message,
    WPARAM word_parameter,
    LPARAM long_parameter
)
{
    switch (message) {
        case WM_CREATE:
            DragAcceptFiles(window, TRUE);
            return 0;

        case WM_COMMAND:
            switch (LOWORD(word_parameter)) {
                case menu_id_open: {
                    WCHAR path[32768];

                    if (open_image_dialog(window, path, ARRAYSIZE(path))) {
                        load_image_into_window(window, path);
                    }

                    return 0;
                }

                case menu_id_exit:
                    DestroyWindow(window);
                    return 0;
            }

            break;

        case WM_KEYDOWN:
            if ((GetKeyState(VK_CONTROL) & 0x8000) &&
                word_parameter == L'O') {
                WCHAR path[32768];

                if (open_image_dialog(window, path, ARRAYSIZE(path))) {
                    load_image_into_window(window, path);
                }

                return 0;
            }

            break;

        case WM_DROPFILES: {
            HDROP drop = (HDROP)word_parameter;
            WCHAR path[32768];

            if (DragQueryFileW(drop, 0, path, ARRAYSIZE(path)) > 0) {
                load_image_into_window(window, path);
            }

            DragFinish(drop);
            return 0;
        }

        case WM_SIZE:
            InvalidateRect(window, NULL, TRUE);
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT paint_struct;
            HDC device_context = BeginPaint(window, &paint_struct);

            draw_image(window, device_context);

            EndPaint(window, &paint_struct);
            return 0;
        }

        case WM_DESTROY:
            DragAcceptFiles(window, FALSE);

            if (global_bitmap != NULL) {
                DeleteObject(global_bitmap);
                global_bitmap = NULL;
            }

            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(
        window,
        message,
        word_parameter,
        long_parameter
    );
}

int WINAPI wWinMain(
    HINSTANCE instance,
    HINSTANCE previous_instance,
    PWSTR command_line,
    int show_command
)
{
    (void)previous_instance;
    (void)command_line;

    HRESULT result = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    if (FAILED(result)) {
        show_hresult_error(NULL, L"COM initialisation", result);
        return 1;
    }

    result = CoCreateInstance(
        &CLSID_WICImagingFactory,
        NULL,
        CLSCTX_INPROC_SERVER,
        &IID_IWICImagingFactory,
        (void **)&global_wic_factory
    );

    if (FAILED(result)) {
        show_hresult_error(NULL, L"WIC factory creation", result);
        CoUninitialize();
        return 1;
    }

    WNDCLASSEXW window_class;
    ZeroMemory(&window_class, sizeof(window_class));

    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.lpszClassName = app_class_name;
    window_class.hCursor = LoadCursorW(NULL, IDC_ARROW);
    window_class.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    window_class.hIconSm = LoadIconW(NULL, IDI_APPLICATION);
    window_class.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    window_class.style = CS_HREDRAW | CS_VREDRAW;

    if (!RegisterClassExW(&window_class)) {
        DWORD error = GetLastError();

        show_hresult_error(
            NULL,
            L"Window class registration",
            HRESULT_FROM_WIN32(error)
        );

        safe_release(global_wic_factory);
        CoUninitialize();

        return 1;
    }

    HWND window = CreateWindowExW(
        0,
        app_class_name,
        app_title,
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        1000,
        700,
        NULL,
        create_app_menu(),
        instance,
        NULL
    );

    if (window == NULL) {
        DWORD error = GetLastError();

        show_hresult_error(
            NULL,
            L"Window creation",
            HRESULT_FROM_WIN32(error)
        );

        safe_release(global_wic_factory);
        CoUninitialize();

        return 1;
    }

    ShowWindow(window, show_command);
    UpdateWindow(window);

    int argument_count = 0;
    WCHAR **arguments = CommandLineToArgvW(GetCommandLineW(), &argument_count);

    if (arguments != NULL) {
        if (argument_count >= 2) {
            load_image_into_window(window, arguments[1]);
        }

        LocalFree(arguments);
    }

    MSG message;

    while (GetMessageW(&message, NULL, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    safe_release(global_wic_factory);
    CoUninitialize();

    return (int)message.wParam;
}

/*
  COMPILE COMMAND
  cl /std:c17 /W4 /DUNICODE /D_UNICODE image_viewer.c /Fe:image_viewer.exe /link /SUBSYSTEM:WINDOWS User32.lib Gdi32.lib Comdlg32.lib Shell32.lib Ole32.lib Windowscodecs.lib Msimg32.lib Uuid.lib
*/
