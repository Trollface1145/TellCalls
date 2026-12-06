#pragma once
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#define SOCKET int
#define INVALID_SOCKET -1
#define SOCKET_ERROR -1
#define closesocket close
#endif

#include <string>
#include <cstdint>
#include <vector>

inline std::string Base64Encode(const std::vector<unsigned char>& data)
{
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    encoded.reserve((data.size() + 2) / 3 * 4);
    for (size_t i = 0; i < data.size(); i += 3)
    {
        unsigned int value = static_cast<unsigned char>(data[i]) << 16;
        if (i + 1 < data.size()) value |= static_cast<unsigned char>(data[i + 1]) << 8;
        if (i + 2 < data.size()) value |= static_cast<unsigned char>(data[i + 2]);
        encoded.push_back(alphabet[(value >> 18) & 0x3f]);
        encoded.push_back(alphabet[(value >> 12) & 0x3f]);
        encoded.push_back(i + 1 < data.size() ? alphabet[(value >> 6) & 0x3f] : '=');
        encoded.push_back(i + 2 < data.size() ? alphabet[value & 0x3f] : '=');
    }
    return encoded;
}

inline std::vector<unsigned char> Base64Decode(const std::string& encoded)
{
    std::vector<unsigned char> result;
    int value = 0;
    int bits = 0;
    for (unsigned char c : encoded)
    {
        int digit;
        if (c >= 'A' && c <= 'Z') digit = c - 'A';
        else if (c >= 'a' && c <= 'z') digit = c - 'a' + 26;
        else if (c >= '0' && c <= '9') digit = c - '0' + 52;
        else if (c == '+') digit = 62;
        else if (c == '/') digit = 63;
        else if (c == '=') break;
        else continue;

        value = (value << 6) | digit;
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            result.push_back(static_cast<unsigned char>((value >> bits) & 0xff));
        }
    }
    return result;
}

inline bool ParsePrivatePacket(const std::string &packet, std::string &target, std::string &content)
{
    const std::string prefix = "{/pc@";
    const std::string separator = ":\"";
    if (packet.rfind(prefix, 0) != 0)
        return false;

    size_t separatorPos = packet.find(separator, prefix.length());
    if (separatorPos == std::string::npos || packet.length() < separatorPos + 4)
        return false;
    if (packet.length() < 2 || packet[packet.length() - 2] != '\"' || packet.back() != '}' )
        return false;

    target = packet.substr(prefix.length(), separatorPos - prefix.length());
    if (target.empty())
        return false;

    size_t contentStart = separatorPos + separator.length();
    size_t contentLength = packet.length() - contentStart - 2;
    content = packet.substr(contentStart, contentLength);
    return true;
}

inline bool ParseImagePacket(const std::string& packet, std::string& data)
{
    const std::string prefix = "{/img:";
    if (packet.rfind(prefix, 0) != 0 || packet.back() != '}')
        return false;
    data = packet.substr(prefix.length(), packet.length() - prefix.length() - 1);
    return !data.empty();
}

inline bool ParsePrivateImagePacket(const std::string& packet, std::string& target, std::string& data)
{
    const std::string prefix = "{/pcimg@";
    const std::string separator = ":\"";
    if (packet.rfind(prefix, 0) != 0)
        return false;
    size_t separatorPos = packet.find(separator, prefix.length());
    if (separatorPos == std::string::npos || packet.length() < separatorPos + 4)
        return false;
    if (packet[packet.length() - 2] != '\"' || packet.back() != '}')
        return false;
    target = packet.substr(prefix.length(), separatorPos - prefix.length());
    if (target.empty())
        return false;
    size_t dataStart = separatorPos + separator.length();
    data = packet.substr(dataStart, packet.length() - dataStart - 2);
    return !data.empty();
}

inline bool ParseRoomPacket(const std::string& packet, const std::string& prefix, std::string& value)
{
    if (packet.rfind(prefix, 0) != 0 || packet.back() != '}')
        return false;
    value = packet.substr(prefix.length(), packet.length() - prefix.length() - 1);
    return !value.empty();
}

inline bool ParseRoomPairPacket(const std::string& packet, const std::string& prefix, std::string& first, std::string& second)
{
    if (packet.rfind(prefix, 0) != 0 || packet.back() != '}')
        return false;
    std::string body = packet.substr(prefix.length(), packet.length() - prefix.length() - 1);
    size_t sep = body.find('|');
    if (sep == std::string::npos)
        return false;
    first = body.substr(0, sep);
    second = body.substr(sep + 1);
    return !first.empty() && !second.empty();
}

inline bool ParseRoomMessagePacket(const std::string& packet, std::string& room, std::string& content)
{
    const std::string prefix = "{/roommsg@";
    const std::string separator = ":\"";
    if (packet.rfind(prefix, 0) != 0)
        return false;
    size_t pos = packet.find(separator, prefix.length());
    if (pos == std::string::npos || packet.length() < pos + 4)
        return false;
    if (packet[packet.length() - 2] != '\"' || packet.back() != '}')
        return false;
    room = packet.substr(prefix.length(), pos - prefix.length());
    content = packet.substr(pos + separator.length(), packet.length() - pos - separator.length() - 2);
    return !room.empty() && !content.empty();
}

inline bool ParseRoomImagePacket(const std::string& packet, std::string& room, std::string& data)
{
    const std::string prefix = "{/roomimg@";
    const std::string separator = ":\"";
    if (packet.rfind(prefix, 0) != 0)
        return false;
    size_t pos = packet.find(separator, prefix.length());
    if (pos == std::string::npos || packet.length() < pos + 4)
        return false;
    if (packet[packet.length() - 2] != '\"' || packet.back() != '}')
        return false;
    room = packet.substr(prefix.length(), pos - prefix.length());
    data = packet.substr(pos + separator.length(), packet.length() - pos - separator.length() - 2);
    return !room.empty() && !data.empty();
}

inline bool SendAll(SOCKET sock, const char* data, int length)
{
    int sent = 0;
    while (sent < length)
    {
        int result = send(sock, data + sent, length - sent, 0);
        if (result <= 0)
            return false;
        sent += result;
    }
    return true;
}

inline bool SendPacket(SOCKET sock, const std::string &msg)
{
    uint32_t len = htonl(static_cast<uint32_t>(msg.length()));
    if (!SendAll(sock, reinterpret_cast<const char *>(&len), sizeof(len)))
        return false;
    return msg.empty() || SendAll(sock, msg.c_str(), static_cast<int>(msg.length()));
}

inline bool RecvPacket(SOCKET sock, std::string &out_msg)
{
    uint32_t len = 0;
    int bytes_received = 0;
    while (bytes_received < sizeof(len))
    {
        int r = recv(sock, reinterpret_cast<char *>(&len) + bytes_received, sizeof(len) - bytes_received, 0);
        if (r <= 0)
            return false;
        bytes_received += r;
    }
    uint32_t msg_len = ntohl(len);
    if (msg_len == 0)
    {
        out_msg = "";
        return true;
    }
    if (msg_len > 64 * 1024 * 1024)
        return false;

    out_msg.resize(msg_len);
    bytes_received = 0;
    while (bytes_received < static_cast<int>(msg_len))
    {
        int r = recv(sock, &out_msg[bytes_received], msg_len - bytes_received, 0);
        if (r <= 0)
            return false;
        bytes_received += r;
    }
    return true;
}