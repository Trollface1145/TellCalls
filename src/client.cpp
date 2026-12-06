#include "protocol.h"
#include "resource.h"
#include <windows.h>
#include <commctrl.h>
#include <thread>
#include <string>
#include <ctime>
#include <richedit.h>
#include <map>
#include <vector>
#include <algorithm>
#include <fstream>
#include <objbase.h>
#include <gdiplus.h>
#include <sstream>

#pragma comment(lib, "comctl32.lib")

using namespace Gdiplus;

ULONG_PTR g_gdiplusToken = 0;
std::wstring g_lastImagePath;
std::string g_lastImageBase64;
std::string g_activeRoom;
std::vector<std::wstring> g_receivedImagePaths;



HWND g_hChatLog = NULL;
HWND g_hInput = NULL;
HWND g_hStatus = NULL;
HWND g_hBtnSend = NULL;
HWND g_hMainWnd = NULL;

SOCKET g_sock = INVALID_SOCKET;
bool g_isConnected = false;
std::string g_ipAddress = "127.0.0.1";
std::string g_username = "Trollface1145";
std::thread g_recvThread;

#define WM_APPEND_CHAT (WM_APP + 1)

// 辅助函数：UTF-8 转 UTF-16 (用于 RichEdit 插入文本防乱码，支持 Emoji)
std::wstring Utf8ToWide(const std::string &utf8Str)
{
    if (utf8Str.empty())
        return L"";
    int size_needed = MultiByteToWideChar(CP_UTF8, 0, &utf8Str[0], (int)utf8Str.size(), NULL, 0);
    std::wstring wstrTo(size_needed, 0);
    MultiByteToWideChar(CP_UTF8, 0, &utf8Str[0], (int)utf8Str.size(), &wstrTo[0], size_needed);
    return wstrTo;
}

// 辅助函数：UTF-16 转 UTF-8 (用于输入框发出去)
std::string WideToUtf8(const std::wstring &wstr)
{
    if (wstr.empty())
        return "";
    int size_needed = WideCharToMultiByte(CP_UTF8, 0, &wstr[0], (int)wstr.size(), NULL, 0, NULL, NULL);
    std::string strTo(size_needed, 0);
    WideCharToMultiByte(CP_UTF8, 0, &wstr[0], (int)wstr.size(), &strTo[0], size_needed, NULL, NULL);
    return strTo;
}

bool SaveTempImage(const std::string &base64, std::wstring &path)
{
    std::vector<unsigned char> data = Base64Decode(base64);
    if (data.empty())
        return false;

    wchar_t tempPath[MAX_PATH] = {0};
    wchar_t tempFile[MAX_PATH] = {0};
    if (!GetTempPathW(MAX_PATH, tempPath))
        return false;
    if (!GetTempFileNameW(tempPath, L"TLC", 0, tempFile))
        return false;

    path = std::wstring(tempFile) + L".png";
    std::ofstream out(path.c_str(), std::ios::binary);
    if (!out)
        return false;
    out.write(reinterpret_cast<const char*>(data.data()), data.size());
    out.close();
    return true;
}

int GetEncoderClsid(const WCHAR* format, CLSID* pClsid)
{
    UINT num = 0, size = 0;
    if (GetImageEncodersSize(&num, &size) != Ok)
        return -1;
    ImageCodecInfo* codecs = reinterpret_cast<ImageCodecInfo*>(malloc(size));
    if (!codecs)
        return -1;
    if (GetImageEncoders(num, size, codecs) != Ok)
    {
        free(codecs);
        return -1;
    }
    for (UINT i = 0; i < num; ++i)
    {
        if (wcscmp(codecs[i].MimeType, format) == 0)
        {
            *pClsid = codecs[i].Clsid;
            free(codecs);
            return i;
        }
    }
    free(codecs);
    return -1;
}

bool EncodeImageFile(const std::wstring& fileName, std::string& base64)
{
    Bitmap source(fileName.c_str(), FALSE);
    if (source.GetLastStatus() != Ok)
        return false;

    UINT width = source.GetWidth();
    UINT height = source.GetHeight();
    const UINT maxSide = 1280;
    UINT newWidth = width, newHeight = height;
    if (width > maxSide || height > maxSide)
    {
        if (width >= height)
        {
            newWidth = maxSide;
            newHeight = height * maxSide / width;
        }
        else
        {
            newHeight = maxSide;
            newWidth = width * maxSide / height;
        }
    }

    Bitmap output(newWidth, newHeight, PixelFormat32bppARGB);
    Graphics graphics(&output);
    graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    graphics.DrawImage(&source, Rect(0, 0, newWidth, newHeight));

    IStream* stream = nullptr;
    if (CreateStreamOnHGlobal(nullptr, TRUE, &stream) != S_OK)
        return false;
    CLSID pngClsid;
    if (GetEncoderClsid(L"image/png", &pngClsid) < 0)
    {
        stream->Release();
        return false;
    }
    if (output.Save(stream, &pngClsid, nullptr) != Ok)
    {
        stream->Release();
        return false;
    }

    STATSTG stat;
    if (stream->Stat(&stat, STATFLAG_NONAME) != S_OK)
    {
        stream->Release();
        return false;
    }
    std::vector<unsigned char> data(static_cast<size_t>(stat.cbSize.QuadPart));
    LARGE_INTEGER pos{};
    stream->Seek(pos, STREAM_SEEK_SET, nullptr);
    ULONG read = 0;
    stream->Read(data.data(), static_cast<ULONG>(data.size()), &read);
    stream->Release();
    if (read != data.size())
        return false;
    base64 = Base64Encode(data);
    return !base64.empty();
}

std::string GetCurrentDate()
{
    std::time_t t = std::time(nullptr);
    std::tm *now = std::localtime(&t);
    char dateStr[20];
    std::strftime(dateStr, sizeof(dateStr), "%Y-%m-%d", now);
    return std::string(dateStr);
}

COLORREF ParseColor(std::string colorStr)
{
    colorStr.erase(remove_if(colorStr.begin(), colorStr.end(), isspace), colorStr.end());
    for (char &c : colorStr)
        c = tolower(c);

    if (colorStr == "red")
        return RGB(255, 0, 0);
    if (colorStr == "green")
        return RGB(0, 200, 0);
    if (colorStr == "blue")
        return RGB(0, 0, 255);
    if (colorStr == "purple")
        return RGB(128, 0, 128);

    if (colorStr.length() == 7 && colorStr[0] == '#')
    {
        auto hexValue = [](const std::string& value) -> int {
            int result = 0;
            for (char c : value)
            {
                result *= 16;
                if (c >= '0' && c <= '9') result += c - '0';
                else if (c >= 'a' && c <= 'f') result += c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') result += c - 'A' + 10;
                else return -1;
            }
            return result;
        };
        int r = hexValue(colorStr.substr(1, 2));
        int g = hexValue(colorStr.substr(3, 2));
        int b = hexValue(colorStr.substr(5, 2));
        if (r >= 0 && g >= 0 && b >= 0)
            return RGB(r, g, b);
    }
    return RGB(0, 0, 0);
}

void InsertRichText(const std::string &text, COLORREF color, bool bold = false)
{
    if (text.empty())
        return;
    int len = GetWindowTextLengthW(g_hChatLog);
    SendMessageW(g_hChatLog, EM_SETSEL, len, len);

    CHARFORMAT2W cf;
    memset(&cf, 0, sizeof(CHARFORMAT2W));
    cf.cbSize = sizeof(CHARFORMAT2W);
    cf.dwMask = CFM_COLOR | CFM_BOLD;
    cf.crTextColor = color;
    cf.dwEffects = bold ? CFE_BOLD : 0;

    SendMessageW(g_hChatLog, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    std::wstring wtext = Utf8ToWide(text);
    SendMessageW(g_hChatLog, EM_REPLACESEL, FALSE, (LPARAM)wtext.c_str());
}

void UpdateWindowStatus()
{
    std::string status = "状态: ";
    status += (g_isConnected ? "已连接到 " : "未连接 ");
    if (g_isConnected)
        status += g_ipAddress;
    status += "  | 用户: " + g_username;
    SetWindowTextW(g_hStatus, Utf8ToWide(status).c_str());

    std::string title = "TellUs (" + std::string(g_isConnected ? "已连接" : "未连接") + ") - " + g_username;
    SetWindowTextW(g_hMainWnd, Utf8ToWide(title).c_str());
}

void AppendRichPayload(const std::string &text)
{
    std::string rest = text;
    while (!rest.empty())
    {
        size_t colorStart = rest.find("{$");
        size_t atStart = rest.find("@");

        if (colorStart == std::string::npos && atStart == std::string::npos)
        {
            InsertRichText(rest, RGB(0, 0, 0));
            break;
        }

        if (atStart != std::string::npos && (colorStart == std::string::npos || atStart < colorStart))
        {
            if (atStart > 0)
                InsertRichText(rest.substr(0, atStart), RGB(0, 0, 0));

            size_t endAt = atStart + 1;
            while (endAt < rest.length())
            {
                unsigned char c = static_cast<unsigned char>(rest[endAt]);
                if (isalnum(c) || c == '_' || c >= 0x80)
                    endAt++;
                else
                    break;
            }
            InsertRichText(rest.substr(atStart, endAt - atStart), RGB(0, 0, 255), true);
            rest = rest.substr(endAt);
            continue;
        }

        if (colorStart != std::string::npos)
        {
            if (colorStart > 0)
                InsertRichText(rest.substr(0, colorStart), RGB(0, 0, 0));

            size_t colorEnd = rest.find("$:\"", colorStart);
            if (colorEnd != std::string::npos)
            {
                std::string colorStr = rest.substr(colorStart + 2, colorEnd - (colorStart + 2));
                size_t textEnd = rest.find("\"}", colorEnd + 3);
                if (textEnd != std::string::npos)
                {
                    std::string content = rest.substr(colorEnd + 3, textEnd - (colorEnd + 3));
                    InsertRichText(content, ParseColor(colorStr));
                    rest = rest.substr(textEnd + 2);
                    continue;
                }
            }
            InsertRichText(rest.substr(colorStart, 1), RGB(0, 0, 0));
            rest = rest.substr(colorStart + 1);
        }
    }
}

void AppendChatText(const std::string &text)
{
    if (text.rfind("[系统] ", 0) == 0)
    {
        const std::string markers[] = {"你已加入房间 ", "静默加入房间 ", "已进入房间 ", "房间 "};
        for (const std::string& marker : markers)
        {
            size_t pos = text.find(marker);
            if (pos != std::string::npos)
            {
                size_t start = pos + marker.length();
                size_t end = text.find_first_of("，。", start);
                std::string room = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
                if (!room.empty()) g_activeRoom = room;
                break;
            }
        }
        if (text.find("已退出房间") != std::string::npos)
            g_activeRoom.clear();
    }

    if (text.rfind("[来自房间", 0) == 0 && text.find("用户") != std::string::npos && text.find("的消息]") != std::string::npos)
    {
        size_t labelEnd = text.find(']');
        if (labelEnd != std::string::npos)
        {
            std::string label = text.substr(0, labelEnd + 1);
            std::string payload = text.substr(labelEnd + 1);
            InsertRichText(label, RGB(0, 0, 0), false);
            AppendRichPayload(payload);
            InsertRichText("\r\n", RGB(0, 0, 0));
            SendMessageW(g_hChatLog, EM_SCROLLCARET, 0, 0);
            return;
        }
    }

    if (text.rfind("[发送图片给所有人]", 0) == 0)
    {
        size_t labelEnd = text.find(']');
        InsertRichText(text.substr(0, labelEnd + 1), RGB(128, 0, 128), true);
        InsertRichText(text.substr(labelEnd + 1), RGB(128, 0, 128));
        InsertRichText("\r\n", RGB(0, 0, 0));
        SendMessageW(g_hChatLog, EM_SCROLLCARET, 0, 0);
        return;
    }

    // 1. 图片包解码并保存到临时文件
    if (text.rfind("[来自", 0) == 0 && text.find("的图片]") != std::string::npos)
    {
        size_t labelEnd = text.find(']');
        if (labelEnd != std::string::npos)
        {
            std::string packet = text.substr(labelEnd + 1);
            std::string imageData;
            if (ParseImagePacket(packet, imageData) && SaveTempImage(imageData, g_lastImagePath))
            {
                g_lastImageBase64 = imageData;
                if (std::find(g_receivedImagePaths.begin(), g_receivedImagePaths.end(), g_lastImagePath) == g_receivedImagePaths.end())
                    g_receivedImagePaths.push_back(g_lastImagePath);
                InsertRichText(text.substr(0, labelEnd + 1) + "[可在菜单查看/保存]", RGB(128, 0, 128), true);
                InsertRichText("\r\n", RGB(0, 0, 0));
                SendMessageW(g_hChatLog, EM_SCROLLCARET, 0, 0);
                return;
            }
        }
    }

    // 2. 私聊包紫色渲染
    if (text.rfind("[来自", 0) == 0 || text.rfind("[发送给用户", 0) == 0)
    {
        size_t labelEnd = text.find(']');
        if (labelEnd != std::string::npos)
        {
            InsertRichText(text.substr(0, labelEnd + 1), RGB(128, 0, 128), true);
            InsertRichText(text.substr(labelEnd + 1), RGB(128, 0, 128));
            InsertRichText("\r\n", RGB(0, 0, 0));
            SendMessageW(g_hChatLog, EM_SCROLLCARET, 0, 0);
            return;
        }
    }

    // 2. 普通富文本解析
    std::string rest = text;
    while (!rest.empty())
    {
        size_t colorStart = rest.find("{$");
        size_t atStart = rest.find("@");

        if (colorStart == std::string::npos && atStart == std::string::npos)
        {
            InsertRichText(rest, RGB(0, 0, 0));
            break;
        }

        if (atStart != std::string::npos && (colorStart == std::string::npos || atStart < colorStart))
        {
            if (atStart > 0)
                InsertRichText(rest.substr(0, atStart), RGB(0, 0, 0));

            size_t endAt = atStart + 1;
            while (endAt < rest.length())
            {
                unsigned char c = static_cast<unsigned char>(rest[endAt]);
                if (isalnum(c) || c == '_' || c >= 0x80)
                    endAt++; // >=0x80 支持中文
                else
                    break;
            }
            InsertRichText(rest.substr(atStart, endAt - atStart), RGB(0, 0, 255), true);
            rest = rest.substr(endAt);
            continue;
        }

        if (colorStart != std::string::npos)
        {
            if (colorStart > 0)
                InsertRichText(rest.substr(0, colorStart), RGB(0, 0, 0));

            size_t colorEnd = rest.find("$:\"", colorStart);
            if (colorEnd != std::string::npos)
            {
                std::string colorStr = rest.substr(colorStart + 2, colorEnd - (colorStart + 2));
                size_t textEnd = rest.find("\"}", colorEnd + 3);

                if (textEnd != std::string::npos)
                {
                    std::string content = rest.substr(colorEnd + 3, textEnd - (colorEnd + 3));
                    InsertRichText(content, ParseColor(colorStr));
                    rest = rest.substr(textEnd + 2);
                    continue;
                }
            }
            InsertRichText(rest.substr(colorStart, 1), RGB(0, 0, 0));
            rest = rest.substr(colorStart + 1);
        }
    }
    InsertRichText("\r\n", RGB(0, 0, 0));
    SendMessageW(g_hChatLog, EM_SCROLLCARET, 0, 0);
}

void ReceiveThread(SOCKET sock)
{
    std::string msg;
    while (RecvPacket(sock, msg))
    {
        std::string *pMsg = new std::string(msg);
        PostMessageA(g_hMainWnd, WM_APPEND_CHAT, 0, (LPARAM)pMsg);
    }
    PostMessageA(g_hMainWnd, WM_APPEND_CHAT, 0, (LPARAM) new std::string("[系统] 与服务器断开连接"));
    g_isConnected = false;
    PostMessageA(g_hMainWnd, WM_COMMAND, IDM_DISCONN, 0);
}

void ConnectToServer(HWND hwnd)
{
    if (g_isConnected)
        return;

    g_sock = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in server_addr{};
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(8888);
    inet_pton(AF_INET, g_ipAddress.c_str(), &server_addr.sin_addr);

    if (connect(g_sock, (sockaddr *)&server_addr, sizeof(server_addr)) == SOCKET_ERROR)
    {
        MessageBoxW(hwnd, L"无法连接到服务器，请检查IP或网络。", L"连接失败", MB_ICONERROR);
        closesocket(g_sock);
        return;
    }

    g_isConnected = true;
    UpdateWindowStatus();

    // 连上后立刻发送 LOGIN 信息注册用户名
    SendPacket(g_sock, "LOGIN:" + g_username);

    AppendChatText("[系统] 成功连接到服务器！");
    SetFocus(g_hInput);

    if (g_recvThread.joinable())
        g_recvThread.join();
    g_recvThread = std::thread(ReceiveThread, g_sock);
}

void UploadImage(HWND hwnd)
{
    if (!g_isConnected)
    {
        MessageBoxW(hwnd, L"尚未连接服务器！", L"提示", MB_ICONWARNING);
        return;
    }

    wchar_t fileName[MAX_PATH] = {0};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFile = fileName;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = L"图片文件 (*.png;*.jpg;*.jpeg;*.bmp;*.gif)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0所有文件 (*.*)\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrTitle = L"选择要发送的图片";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;

    if (!GetOpenFileNameW(&ofn))
        return;

    std::string base64;
    if (!EncodeImageFile(fileName, base64))
    {
        MessageBoxW(hwnd, L"图片读取或编码失败！", L"错误", MB_ICONERROR);
        return;
    }

    std::string packet = g_activeRoom.empty()
        ? "{/img:" + base64 + "}"
        : "{/roomimg@" + g_activeRoom + ":\"" + base64 + "\"}";
    if (!SendPacket(g_sock, packet))
    {
        MessageBoxW(hwnd, L"图片发送失败！", L"错误", MB_ICONERROR);
        return;
    }

    g_lastImagePath = fileName;
    g_lastImageBase64 = base64;
    AppendChatText("[发送图片给所有人]已发送 " + std::to_string(base64.size()) + " 字节");
}

void ViewAllReceivedImages(HWND hwnd)
{
    if (g_receivedImagePaths.empty())
    {
        MessageBoxW(hwnd, L"当前没有接收到的图片。", L"提示", MB_ICONINFORMATION);
        return;
    }

    for (const std::wstring& path : g_receivedImagePaths)
        ShellExecuteW(hwnd, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void ViewLastImage(HWND hwnd)
{
    if (g_lastImagePath.empty())
    {
        MessageBoxW(hwnd, L"当前没有可查看的图片。", L"提示", MB_ICONINFORMATION);
        return;
    }
    ShellExecuteW(hwnd, L"open", g_lastImagePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void SaveLastImage(HWND hwnd)
{
    if (g_lastImageBase64.empty())
    {
        MessageBoxW(hwnd, L"当前没有可保存的图片。", L"提示", MB_ICONINFORMATION);
        return;
    }

    wchar_t fileName[MAX_PATH] = {0};
    wcscpy_s(fileName, L"TellUsImage.png");
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFile = fileName;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = L"PNG 图片 (*.png)\0*.png\0所有文件 (*.*)\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrTitle = L"保存图片";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;

    if (!GetSaveFileNameW(&ofn))
        return;

    std::vector<unsigned char> data = Base64Decode(g_lastImageBase64);
    std::ofstream out(fileName, std::ios::binary);
    if (!out)
    {
        MessageBoxW(hwnd, L"无法保存图片！", L"错误", MB_ICONERROR);
        return;
    }
    out.write(reinterpret_cast<const char*>(data.data()), data.size());
}

void SendMessageToServer()
{
    if (!g_isConnected)
    {
        MessageBoxW(g_hMainWnd, L"尚未连接服务器！", L"提示", MB_ICONWARNING);
        return;
    }
    int len = GetWindowTextLengthW(g_hInput);
    if (len > 0)
    {
        std::wstring wbuf(len + 1, L'\0');
        int copied = GetWindowTextW(g_hInput, &wbuf[0], len + 1);
        wbuf.resize(copied);
        std::string utf8buf = WideToUtf8(wbuf);

        if (utf8buf == "/help")
        {
            AppendChatText("--TellUs Help--\r\n/room 房间名 -- 创建房间\r\n/join 房间名 -- 申请加入房间\r\n/enter 房间名 -- 进入房间\r\n/leave 房间名 -- 退出房间\r\n/delete 房间名 -- 删除房间\r\n/approve 房间名 用户名 [-qj] -- 批准加入申请\r\n/reject 房间名 用户名 -- 拒绝加入申请\r\n/kick 房间名 用户名 -- 踢出成员\r\n/ban 房间名 用户名 -- 封禁成员\r\n/unban 房间名 用户名 -- 解封成员\r\n/transfer 房间名 用户名 -- 转让房主\r\n/userlist -- 查看在线用户\r\n/pc 用户名 消息 -- 发送私聊\r\n/help -- 显示命令大全");
            SetWindowTextW(g_hInput, L"");
            return;
        }

        if (utf8buf.rfind("/room ", 0) == 0)
        {
            std::istringstream in(utf8buf);
            std::string slash, action, arg1, arg2, arg3;
            in >> slash >> action >> arg1;
            if (action == "create" && !arg1.empty()) { g_activeRoom = arg1; SendPacket(g_sock, "{/roomcreate:" + arg1 + "}"); }
            else if (action == "join" && !arg1.empty()) SendPacket(g_sock, "{/roomrequest:" + arg1 + "}");
            else if (action == "enter" && !arg1.empty()) { g_activeRoom = arg1; SendPacket(g_sock, "{/roomenter:" + arg1 + "}"); }
            else if (action == "leave") { std::string room = !arg1.empty() ? arg1 : g_activeRoom; if (!room.empty()) SendPacket(g_sock, "{/roomleave:" + room + "}"); if (g_activeRoom == room) g_activeRoom.clear(); }
            else if (action == "delete" && !arg1.empty()) SendPacket(g_sock, "{/roomdelete:" + arg1 + "}");
            else if (action == "list") SendPacket(g_sock, "{/roomlist}");
            else if (action == "approve" || action == "reject" || action == "kick" || action == "ban" || action == "unban" || action == "transfer")
            {
                in >> arg2;
                if (!arg1.empty() && !arg2.empty())
                {
                    std::string prefix = action == "approve" ? "{/roomapprove:" : action == "reject" ? "{/roomreject:" : action == "kick" ? "{/roomkick:" : action == "ban" ? "{/roomban:" : action == "unban" ? "{/roomunban:" : "{/roomtransfer:";
                    in >> arg3;
                    SendPacket(g_sock, prefix + arg1 + "|" + arg2 + (arg3 == "-qj" ? "|-qj" : "") + "}");
                }
            }
        }
        else if (utf8buf.rfind("/join ", 0) == 0) SendPacket(g_sock, "{/roomrequest:" + utf8buf.substr(6) + "}");
        else if (utf8buf.rfind("/enter ", 0) == 0) { g_activeRoom = utf8buf.substr(7); SendPacket(g_sock, "{/roomenter:" + g_activeRoom + "}"); }
        else if (utf8buf.rfind("/leave ", 0) == 0) { std::string room = utf8buf.substr(7); SendPacket(g_sock, "{/roomleave:" + room + "}"); if (g_activeRoom == room) g_activeRoom.clear(); }
        else if (utf8buf.rfind("/delete ", 0) == 0) SendPacket(g_sock, "{/roomdelete:" + utf8buf.substr(8) + "}");
        else if (utf8buf == "/userlist") SendPacket(g_sock, "{/userlist}");
        else if (utf8buf.rfind("/approve ", 0) == 0 || utf8buf.rfind("/reject ", 0) == 0 || utf8buf.rfind("/kick ", 0) == 0 || utf8buf.rfind("/ban ", 0) == 0 || utf8buf.rfind("/unban ", 0) == 0 || utf8buf.rfind("/transfer ", 0) == 0)
        {
            size_t s1 = utf8buf.find(' ');
            size_t s2 = utf8buf.find(' ', s1 + 1);
            if (s1 != std::string::npos && s2 != std::string::npos)
            {
                std::string action = utf8buf.substr(1, s1 - 1);
                std::string room = utf8buf.substr(s1 + 1, s2 - s1 - 1);
                size_t s3 = utf8buf.find(' ', s2 + 1);
                std::string user = s3 == std::string::npos
                    ? utf8buf.substr(s2 + 1)
                    : utf8buf.substr(s2 + 1, s3 - s2 - 1);
                std::string prefix = action == "approve" ? "{/roomapprove:" : action == "reject" ? "{/roomreject:" : action == "kick" ? "{/roomkick:" : action == "ban" ? "{/roomban:" : action == "unban" ? "{/roomunban:" : "{/roomtransfer:";
                std::string quiet = s3 != std::string::npos && utf8buf.substr(s3 + 1) == "-qj" ? "|-qj" : "";
                SendPacket(g_sock, prefix + room + "|" + user + quiet + "}");
            }
        }
        else if (utf8buf.rfind("/pc ", 0) == 0)
        {
            size_t space = utf8buf.find(' ', 4);
            if (space != std::string::npos)
            {
                std::string target = utf8buf.substr(4, space - 4);
                std::string content = utf8buf.substr(space + 1);
                SendPacket(g_sock, "{/pc@" + target + ":\"" + content + "\"}");
                AppendChatText("[发送给用户" + target + "]" + content);
            }
        }
        else
        {
            if (!g_activeRoom.empty())
            {
                SendPacket(g_sock, "{/roommsg@" + g_activeRoom + ":\"" + utf8buf + "\"}");
                AppendChatText("[来自房间" + g_activeRoom + "用户" + g_username + "的消息]" + utf8buf);
            }
            else if (utf8buf.rfind("{/pc@", 0) == 0)
            {
                SendPacket(g_sock, utf8buf);
                AppendChatText(utf8buf);
            }
            else
            {
                SendPacket(g_sock, utf8buf);
            }
        }

        SetWindowTextW(g_hInput, L"");
    }
}

LRESULT CALLBACK InputBoxProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
{
    if (msg == WM_KEYDOWN && wParam == VK_RETURN)
    {
        SendMessageToServer();
        return 0;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

INT_PTR CALLBACK LoginDlgProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_INITDIALOG:
        SetDlgItemTextW(hDlg, IDC_EDIT_USER, Utf8ToWide(g_username).c_str());
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK)
        {
            wchar_t buf[256];
            GetDlgItemTextW(hDlg, IDC_EDIT_USER, buf, 256);
            g_username = WideToUtf8(buf);
            if (g_username.empty())
                g_username = "Anonymous";
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        else if (LOWORD(wParam) == IDCANCEL)
        {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == SC_CLOSE)
        {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    case WM_CLOSE:
        EndDialog(hDlg, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK SettingsDlgProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_INITDIALOG:
        SetDlgItemTextW(hDlg, IDC_EDIT_IP, Utf8ToWide(g_ipAddress).c_str());
        SetDlgItemTextW(hDlg, IDC_EDIT_NAME, Utf8ToWide(g_username).c_str());
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK)
        {
            wchar_t buf[256];
            GetDlgItemTextW(hDlg, IDC_EDIT_IP, buf, 256);
            g_ipAddress = WideToUtf8(buf);
            GetDlgItemTextW(hDlg, IDC_EDIT_NAME, buf, 256);
            g_username = WideToUtf8(buf);
            UpdateWindowStatus();
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        else if (LOWORD(wParam) == IDCANCEL)
        {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    case WM_CLOSE:
        EndDialog(hDlg, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_CREATE:
    {
        g_hMainWnd = hwnd;
        HMENU hMenu = CreateMenu();
        HMENU hMenuSet = CreatePopupMenu();
        HMENU hMenuConn = CreatePopupMenu();
        HMENU hMenuEdit = CreatePopupMenu();
        HMENU hMenuHelp = CreatePopupMenu();
        HMENU hMenuImage = CreatePopupMenu();
        HMENU hMenuRoom = CreatePopupMenu();

        AppendMenuW(hMenuSet, MF_STRING, IDM_SETTINGS, L"设置 IP 与用户(&T)");
        AppendMenuW(hMenuConn, MF_STRING, IDM_CONNECT, L"连接服务器(&C)");
        AppendMenuW(hMenuConn, MF_STRING, IDM_DISCONN, L"断开连接(&D)");
        AppendMenuW(hMenuConn, MF_SEPARATOR, 0, NULL);
        AppendMenuW(hMenuConn, MF_STRING, IDM_EXIT, L"退出(&X)");
        AppendMenuW(hMenuEdit, MF_STRING, IDM_COPY, L"复制全部(&C)");
        AppendMenuW(hMenuHelp, MF_STRING, IDM_ABOUT, L"关于 TellUs(&H)");
        AppendMenuW(hMenuImage, MF_STRING, IDM_UPLOAD_IMAGE, L"上传图片(&U)");
        AppendMenuW(hMenuImage, MF_STRING, IDM_VIEW_IMAGE, L"查看最近图片(&V)");
        AppendMenuW(hMenuImage, MF_STRING, IDM_SAVE_IMAGE, L"保存最近图片(&S)");
        AppendMenuW(hMenuImage, MF_STRING, IDM_VIEW_ALL_RECEIVED_IMAGES, L"查看所有接收到的图片(&A)");
        AppendMenuW(hMenuRoom, MF_STRING, IDM_ROOM_LIST, L"房间列表(&L)");
        AppendMenuW(hMenuRoom, MF_STRING, IDM_ROOM_CREATE, L"创建房间(&C)");
        AppendMenuW(hMenuRoom, MF_STRING, IDM_ROOM_JOIN, L"申请加入(&J)");
        AppendMenuW(hMenuRoom, MF_STRING, IDM_ROOM_LEAVE, L"退出房间(&E)");
        AppendMenuW(hMenuRoom, MF_STRING, IDM_ROOM_MANAGE, L"房间管理(&M)");

        AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hMenuSet, L"设置(T)");
        AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hMenuConn, L"连接(C)");
        AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hMenuEdit, L"编辑(E)");
        AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hMenuImage, L"图片(I)");
        AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hMenuRoom, L"房间(R)");
        AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hMenuHelp, L"帮助(H)");
        SetMenu(hwnd, hMenu);

        g_hChatLog = CreateWindowExW(WS_EX_CLIENTEDGE, MSFTEDIT_CLASS, L"",
                                     WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
                                     0, 0, 0, 0, hwnd, NULL, NULL, NULL);

        g_hInput = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                   WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                   0, 0, 0, 0, hwnd, (HMENU)ID_INPUT_CHAT, NULL, NULL);

        g_hBtnSend = CreateWindowW(L"BUTTON", L"发送(S)", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                   0, 0, 0, 0, hwnd, (HMENU)ID_BTN_SEND, NULL, NULL);

        g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"",
                                    WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, hwnd, NULL, NULL, NULL);

        UpdateWindowStatus();

        HFONT hFont = CreateFontW(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                  DEFAULT_PITCH | FF_SWISS, L"MS Shell Dlg");
        SendMessageW(g_hChatLog, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessageW(g_hInput, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessageW(g_hBtnSend, WM_SETFONT, (WPARAM)hFont, TRUE);

        SetWindowSubclass(g_hInput, InputBoxProc, 0, 0);
        break;
    }
    case WM_SIZE:
    {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int statusHeight = 25;
        int inputHeight = 30;
        int padding = 10;
        MoveWindow(g_hChatLog, padding, padding, rc.right - 2 * padding, rc.bottom - inputHeight - statusHeight - 3 * padding, TRUE);
        MoveWindow(g_hInput, padding, rc.bottom - statusHeight - inputHeight - padding, rc.right - 100 - 2 * padding, inputHeight, TRUE);
        MoveWindow(g_hBtnSend, rc.right - 90 - padding, rc.bottom - statusHeight - inputHeight - padding, 90, inputHeight, TRUE);
        SendMessage(g_hStatus, WM_SIZE, 0, 0);
        break;
    }
    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case IDM_SETTINGS:
            DialogBoxParamW(GetModuleHandle(NULL), MAKEINTRESOURCEW(IDD_SETTINGS_DLG), hwnd, SettingsDlgProc, 0);
            break;
        case IDM_CONNECT:
            ConnectToServer(hwnd);
            break;
        case IDM_DISCONN:
            if (g_isConnected)
            {
                // 修复退出时线程卡死问题
                shutdown(g_sock, SD_BOTH);
                closesocket(g_sock);
                g_isConnected = false;
                UpdateWindowStatus();
                AppendChatText("[系统] 已主动断开连接。");
            }
            break;
        case IDM_EXIT:
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            break;
        case IDM_COPY:
        {
            int len = GetWindowTextLengthW(g_hChatLog);
            if (len > 0)
            {
                wchar_t *buf = new wchar_t[len + 1];
                GetWindowTextW(g_hChatLog, buf, len + 1);
                if (OpenClipboard(hwnd))
                {
                    EmptyClipboard();
                    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, (len + 1) * sizeof(wchar_t));
                    memcpy(GlobalLock(hMem), buf, (len + 1) * sizeof(wchar_t));
                    GlobalUnlock(hMem);
                    SetClipboardData(CF_UNICODETEXT, hMem);
                    CloseClipboard();
                }
                delete[] buf;
            }
            break;
        }
        case IDM_UPLOAD_IMAGE:
            UploadImage(hwnd);
            break;
        case IDM_VIEW_IMAGE:
            ViewLastImage(hwnd);
            break;
        case IDM_SAVE_IMAGE:
            SaveLastImage(hwnd);
            break;
        case IDM_VIEW_ALL_RECEIVED_IMAGES:
            ViewAllReceivedImages(hwnd);
            break;
        case IDM_ROOM_LIST:
            SendPacket(g_sock, "{/roomlist}");
            break;
        case IDM_ROOM_CREATE:
            SetWindowTextW(g_hInput, L"/room create ");
            SetFocus(g_hInput);
            break;
        case IDM_ROOM_JOIN:
            SetWindowTextW(g_hInput, L"/room join ");
            SetFocus(g_hInput);
            break;
        case IDM_ROOM_LEAVE:
            SetWindowTextW(g_hInput, L"/room leave ");
            SetFocus(g_hInput);
            break;
        case IDM_ROOM_MANAGE:
            SetWindowTextW(g_hInput, L"/room approve 房间名 用户名");
            SetFocus(g_hInput);
            break;
        case IDM_ABOUT:
            MessageBoxW(hwnd, L"TellUs v1.0\r\nTellUs, tell us! Feel free to speak your mind here!\r\n\r\nDo it, do what you want to do,\r\nin a blink, in a moment, take it a little lighter.\r\n\r\n基于 C++17 与 Win32 API 手搓\r\nCopyright (c) 2026 Creative Gears", L"关于", MB_OK | MB_ICONINFORMATION);
            break;
        case ID_BTN_SEND:
            SendMessageToServer();
            break;
        }
        break;
    case WM_APPEND_CHAT:
    {
        std::string *pMsg = reinterpret_cast<std::string *>(lParam);
        AppendChatText(*pMsg);
        delete pMsg;
        break;
    }
    case WM_CLOSE:
        if (g_isConnected)
        {
            shutdown(g_sock, SD_BOTH);
            closesocket(g_sock);
        }
        DestroyWindow(hwnd);
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        break;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return 0;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow)
{
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);

    GdiplusStartupInput gdiplusStartupInput;
    GdiplusStartup(&g_gdiplusToken, &gdiplusStartupInput, nullptr);

    LoadLibraryW(L"Msftedit.dll");

    if (DialogBoxParamW(hInst, MAKEINTRESOURCEW(IDD_LOGIN_DLG), NULL, LoginDlgProc, 0) != IDOK)
    {
        return 0;
    }

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"TellUsClass";
    RegisterClassW(&wc);

    std::string title = "TellUs - Face-to-Face Tell (" + g_username + ")";
    HWND hwnd = CreateWindowW(L"TellUsClass", Utf8ToWide(title).c_str(),
                              WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 500, 400, NULL, NULL, hInst, NULL);

    ShowWindow(hwnd, nCmdShow);

    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0))
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    GdiplusShutdown(g_gdiplusToken);
    WSACleanup();
    return 0;
}