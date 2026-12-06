#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #pragma comment(lib, "ws2_32.lib")
#else
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <unistd.h>
    #include <arpa/inet.h>
    #include <cstring>
    #define SOCKET int           // Map the Windows SOCKET type to a Linux int
    #define INVALID_SOCKET -1
    #define closesocket close    // Map closesocket to close
#endif
#include "protocol.h"
#include <csignal>
#include <iostream>
#include <thread>
#include <vector>
#include <mutex>
#include <map>
#include <set>
#include <algorithm>
#include <string>
#include <sstream>

struct Room {
    std::string owner;
    std::set<std::string> members;
    std::set<std::string> banned;
    std::set<std::string> pending;
};

std::vector<SOCKET> g_clients;
std::map<std::string, SOCKET> g_online_users;
std::map<std::string, Room> g_rooms;
std::set<std::string> g_global_banned;
std::map<std::string, std::set<std::string>> g_active_rooms;
std::mutex g_mutex;

void Broadcast(const std::string& msg, SOCKET sender) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (SOCKET client : g_clients)
        if (client != sender)
            SendPacket(client, msg);
}

void RoutePrivate(const std::string& target, const std::string& msg, SOCKET sender) {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_online_users.find(target);
    if (it != g_online_users.end()) SendPacket(it->second, msg);
    else SendPacket(sender, "[系统] 对方不在线或拼写错误！");
}

void SendToUser(const std::string& user, const std::string& msg) {
    auto it = g_online_users.find(user);
    if (it != g_online_users.end()) SendPacket(it->second, msg);
}

void SendRoom(const std::string& roomName, const std::string& msg) {
    auto roomIt = g_rooms.find(roomName);
    if (roomIt == g_rooms.end()) return;
    for (const auto& name : roomIt->second.members) SendToUser(name, msg);
}

std::vector<std::string> SplitWords(const std::string& line) {
    std::vector<std::string> words;
    std::istringstream in(line);
    std::string word;
    while (in >> word) words.push_back(word);
    return words;
}

void PrintRoomList() {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::cout << "Room list:" << std::endl;
    if (g_rooms.empty()) {
        std::cout << "  (none)" << std::endl;
        return;
    }
    for (const auto& item : g_rooms) {
        std::cout << "  " << item.first << " owner=" << item.second.owner
                  << " members=" << item.second.members.size()
                  << " pending=" << item.second.pending.size()
                  << " banned=" << item.second.banned.size() << std::endl;
    }
}

void Repl() {
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        if (line[0] != '/') {
            std::cout << "Unknown command. Use / prefix. Enter /help for help." << std::endl;
            continue;
        }
        std::vector<std::string> a = SplitWords(line);
        std::string cmd = a[0];

        if (cmd == "/help") {
            std::cout << "--TellUs Server Help--" << std::endl
                      << "/help -- Show all commands" << std::endl
                      << "/rooms -- List rooms" << std::endl
                      << "/pending -- List pending join requests" << std::endl
                      << "/users -- List online users" << std::endl
                      << "/create room [owner] -- Create a room" << std::endl
                      << "/delete room -- Delete a room" << std::endl
                      << "/approve room user [-qj] -- Approve request; -qj silently joins a user" << std::endl
                      << "/reject room user -- Reject join request" << std::endl
                      << "/kick room user -- Kick room member" << std::endl
                      << "/ban room user -- Ban room user" << std::endl
                      << "/unban room user -- Unban room user" << std::endl
                      << "/transfer room user -- Transfer ownership" << std::endl
                      << "/globalban user -- Globally ban user" << std::endl
                      << "/globalunban user -- Globally unban user" << std::endl
                      << "/quit -- Exit server" << std::endl;
        } else if (cmd == "/quit") {
            std::cout << "Exiting TellUs server..." << std::endl;
            break;
        } else if (cmd == "/rooms") {
            PrintRoomList();
        } else if (cmd == "/pending") {
            std::lock_guard<std::mutex> lock(g_mutex);
            std::cout << "Pending join requests:" << std::endl;
            bool found = false;
            for (const auto& item : g_rooms) {
                if (item.second.pending.empty()) continue;
                found = true;
                std::cout << "  Room " << item.first << ":";
                for (const auto& u : item.second.pending) std::cout << " " << u;
                std::cout << std::endl;
            }
            if (!found) std::cout << "  (none)" << std::endl;
        } else if (cmd == "/users") {
            std::lock_guard<std::mutex> lock(g_mutex);
            std::cout << "Online users:" << std::endl;
            for (const auto& u : g_online_users) std::cout << "  " << u.first << std::endl;
        } else if ((cmd == "/create" || cmd == "/delete") && a.size() >= 2) {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (cmd == "/create") {
                if (g_rooms.count(a[1])) std::cout << "Room already exists." << std::endl;
                else {
                    Room r;
                    r.owner = a.size() >= 3 ? a[2] : "Server";
                    if (r.owner != "Server") r.members.insert(r.owner);
                    g_rooms[a[1]] = r;
                    std::cout << "Created room " << a[1] << "; owner=" << r.owner << "." << std::endl;
                    SendToUser(r.owner, "[系统] 管理员已创建房间 " + a[1] + "，你是房主。");
                }
            } else {
                auto it = g_rooms.find(a[1]);
                if (it == g_rooms.end()) std::cout << "Room does not exist." << std::endl;
                else {
                    for (const auto& u : it->second.members) SendToUser(u, "[系统] 房间 " + a[1] + " 已被管理员删除。");
                    g_rooms.erase(it);
                    std::cout << "Deleted room " << a[1] << "." << std::endl;
                }
            }
        } else if ((cmd == "/ban" || cmd == "/unban" || cmd == "/kick" || cmd == "/approve" || cmd == "/reject" || cmd == "/transfer") && a.size() >= 3) {
            std::lock_guard<std::mutex> lock(g_mutex);
            auto it = g_rooms.find(a[1]);
            if (it == g_rooms.end()) { std::cout << "Room does not exist." << std::endl; continue; }
            Room& r = it->second;
            if (cmd == "/ban") {
                r.members.erase(a[2]); r.pending.erase(a[2]); r.banned.insert(a[2]); g_active_rooms[a[2]].erase(a[1]);
                SendToUser(a[2], "[系统] 你已被房间封禁：" + a[1] + ".");
                std::cout << "Banned " << a[2] << " from room " << a[1] << "." << std::endl;
            } else if (cmd == "/unban") {
                r.banned.erase(a[2]); SendToUser(a[2], "[系统] 你已被房间 " + a[1] + " 解封。");
                std::cout << "Unbanned " << a[2] << " from room " << a[1] << "." << std::endl;
            } else if (cmd == "/kick") {
                r.members.erase(a[2]); g_active_rooms[a[2]].erase(a[1]); SendToUser(a[2], "[系统] 你已被房间 " + a[1] + " 踢出。");
                std::cout << "Kicked " << a[2] << " from room " << a[1] << "." << std::endl;
            } else if (cmd == "/transfer") {
                if (!r.members.count(a[2])) std::cout << "Target user is not a room member." << std::endl;
                else { r.owner = a[2]; SendToUser(a[2], "[系统] 你已成为房间房主：" + a[1] + "."); std::cout << "Transferred room " << a[1] << " to " << a[2] << "." << std::endl; }
            } else if (cmd == "/approve") {
                if (r.banned.count(a[2])) { std::cout << "User is banned; unban before approval." << std::endl; continue; }
                if (r.members.count(a[2])) { std::cout << "User is already a room member." << std::endl; continue; }
                bool quietJoin = a.size() >= 4 && a[3] == "-qj";
                if (quietJoin) {
                    r.pending.erase(a[2]); r.members.insert(a[2]); g_active_rooms[a[2]].insert(a[1]);
                    SendToUser(a[2], "[系统] 房主已将你静默加入房间 " + a[1] + "，已自动进入。");
                    std::cout << "Silently added " << a[2] << " to room " << a[1] << "." << std::endl;
                } else if (r.pending.count(a[2])) {
                    r.pending.erase(a[2]); r.members.insert(a[2]); g_active_rooms[a[2]].insert(a[1]);
                    SendToUser(a[2], "[系统] 你的加入申请已通过，已进入房间 " + a[1] + ".");
                    std::cout << "Approved " << a[2] << " for room " << a[1] << "." << std::endl;
                } else {
                    std::cout << "No join request; use /approve " << a[1] << " " << a[2] << " -qj to silently add." << std::endl;
                }
            } else {
                r.pending.erase(a[2]); SendToUser(a[2], "[系统] 你加入房间 " + a[1] + " 的申请已被拒绝。");
                std::cout << "Rejected " << a[2] << " for room " << a[1] << "." << std::endl;
            }
        } else if ((cmd == "/globalban" || cmd == "/globalunban") && a.size() >= 2) {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (cmd == "/globalban") {
                g_global_banned.insert(a[1]);
                g_active_rooms.erase(a[1]);
                for (auto& room : g_rooms) { room.second.members.erase(a[1]); room.second.pending.erase(a[1]); }
                auto it = g_online_users.find(a[1]);
                if (it != g_online_users.end()) { shutdown(it->second, SD_BOTH); closesocket(it->second); }
                std::cout << "Globally banned " << a[1] << "." << std::endl;
            } else {
                g_global_banned.erase(a[1]); std::cout << "Globally unbanned " << a[1] << "." << std::endl;
            }
        } else {
            std::cout << "Invalid command or arguments. Enter /help for help." << std::endl;
        }
    }
}

void HandleClient(SOCKET client) {
    std::string msg;
    std::string clientName = "Unknown";

    while (RecvPacket(client, msg)) {
        if (msg.rfind("LOGIN:", 0) == 0) {
            clientName = msg.substr(6);
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_global_banned.count(clientName)) {
                SendPacket(client, "[系统] 你已被服务器全局封禁，无法连接。");
                closesocket(client);
                return;
            }
            g_online_users[clientName] = client;
            std::cout << "[+] User online: " << clientName << std::endl;
            continue;
        }

        std::cout << "[Received] " << msg << std::endl;

        if (msg == "{/roomlist}") {
            std::lock_guard<std::mutex> lock(g_mutex);
            std::string list = "[房间列表]";
            for (const auto& room : g_rooms) list += " " + room.first + "(" + room.second.owner + ")";
            SendPacket(client, list.empty() ? "[房间列表] 无房间" : list);
            continue;
        }

        std::string value, first, second;
        if (ParseRoomPacket(msg, "{/roomcreate:", value)) {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_rooms.count(value)) SendPacket(client, "[系统] 房间已存在。");
            else { Room r; r.owner = clientName; r.members.insert(clientName); g_rooms[value] = r; g_active_rooms[clientName].insert(value); SendPacket(client, "[系统] 房间 " + value + " 创建成功，你是房主，已自动进入。"); }
            continue;
        }
        if (ParseRoomPacket(msg, "{/roomrequest:", value)) {
            std::lock_guard<std::mutex> lock(g_mutex);
            auto it = g_rooms.find(value);
            if (it == g_rooms.end()) SendPacket(client, "[系统] 房间不存在。");
            else if (it->second.banned.count(clientName)) SendPacket(client, "[系统] 你已被该房间封禁。");
            else if (it->second.members.count(clientName)) SendPacket(client, "[系统] 你已是房间成员。");
            else if (it->second.pending.count(clientName)) SendPacket(client, "[系统] 加入申请已提交，请等待审批。");
            else { it->second.pending.insert(clientName); SendToUser(it->second.owner, "[系统] " + clientName + "申请加入房间 " + value + "。"); SendPacket(client, "[系统] 加入申请已发送，等待房主审批。"); }
            continue;
        }
        if (ParseRoomPacket(msg, "{/roomenter:", value)) {
            std::lock_guard<std::mutex> lock(g_mutex);
            auto it = g_rooms.find(value);
            if (it == g_rooms.end()) SendPacket(client, "[系统] 房间不存在。");
            else if (it->second.banned.count(clientName)) SendPacket(client, "[系统] 你已被该房间封禁。");
            else if (!it->second.members.count(clientName)) SendPacket(client, "[系统] 你尚未加入该房间，请先申请加入。");
            else { g_active_rooms[clientName].insert(value); SendPacket(client, "[系统] 已进入房间 " + value + "."); }
            continue;
        }
        if (ParseRoomPacket(msg, "{/roomleave:", value)) {
            std::lock_guard<std::mutex> lock(g_mutex);
            auto it = g_rooms.find(value);
            if (it == g_rooms.end()) SendPacket(client, "[系统] 房间不存在。");
            else if (it->second.owner == clientName) SendPacket(client, "[系统] 房主不能直接退出，请转让房主、退出但保留房间或删除房间。");
            else { it->second.members.erase(clientName); g_active_rooms[clientName].erase(value); SendPacket(client, "[系统] 已退出房间 " + value + "."); }
            continue;
        }
        if (ParseRoomPacket(msg, "{/roomdelete:", value)) {
            std::lock_guard<std::mutex> lock(g_mutex);
            auto it = g_rooms.find(value);
            if (it == g_rooms.end()) SendPacket(client, "[系统] 房间不存在。");
            else if (it->second.owner != clientName) SendPacket(client, "[系统] 只有房主可以删除房间。");
            else { for (const auto& u : it->second.members) SendToUser(u, "[系统] 房间 " + value + " 已被房主删除。"); g_rooms.erase(it); }
            continue;
        }
        if (ParseRoomPairPacket(msg, "{/roompair:", first, second)) {
            std::lock_guard<std::mutex> lock(g_mutex);
            continue;
        }

        if (ParseRoomMessagePacket(msg, first, second)) {
            std::lock_guard<std::mutex> lock(g_mutex);
            auto it = g_rooms.find(first);
            if (it == g_rooms.end()) SendPacket(client, "[系统] 房间不存在。");
            else if (it->second.banned.count(clientName)) SendPacket(client, "[系统] 你已被该房间封禁，无法发言。");
            else if (!it->second.members.count(clientName)) SendPacket(client, "[系统] 你不是该房间成员，无法发言。");
            else if (!g_active_rooms[clientName].count(first)) SendPacket(client, "[系统] 请先进入房间 " + first + ".");
            else for (const auto& u : it->second.members)
                if (u != clientName)
                    SendToUser(u, "[来自房间" + first + "用户" + clientName + "的消息]" + second);
            continue;
        }

        if (msg.rfind("{/roomapprove:", 0) == 0 || msg.rfind("{/roomreject:", 0) == 0 || msg.rfind("{/roomkick:", 0) == 0 || msg.rfind("{/roomban:", 0) == 0 || msg.rfind("{/roomunban:", 0) == 0 || msg.rfind("{/roomtransfer:", 0) == 0) {
            std::string prefix = msg.rfind("{/roomapprove:", 0) == 0 ? "{/roomapprove:" : msg.rfind("{/roomreject:", 0) == 0 ? "{/roomreject:" : msg.rfind("{/roomkick:", 0) == 0 ? "{/roomkick:" : msg.rfind("{/roomban:", 0) == 0 ? "{/roomban:" : msg.rfind("{/roomtransfer:", 0) == 0 ? "{/roomtransfer:" : "{/roomunban:";
            if (ParseRoomPairPacket(msg, prefix, first, second)) {
                std::lock_guard<std::mutex> lock(g_mutex);
                auto it = g_rooms.find(first);
                if (it == g_rooms.end()) SendPacket(client, "[系统] 房间不存在。");
                else if (it->second.owner != clientName) SendPacket(client, "[系统] 只有房主可以管理房间。");
                else {
                    std::string approveUser = second;
                    bool quietJoin = false;
                    size_t quietSep = second.find('|');
                    if (quietSep != std::string::npos) {
                        approveUser = second.substr(0, quietSep);
                        quietJoin = second.substr(quietSep + 1) == "-qj";
                    }

                    if (prefix == "{/roomtransfer:") {
                        if (it->second.members.count(approveUser)) {
                            it->second.owner = approveUser;
                            SendToUser(approveUser, "[系统] 你已成为房间 " + first + " 的房主。");
                            SendPacket(client, "[系统] 房间 " + first + " 已转让给 " + approveUser + ".");
                        } else SendPacket(client, "[系统] 目标用户不是房间成员。");
                    }
                    else if (prefix == "{/roomapprove:") {
                        if (it->second.banned.count(approveUser)) SendPacket(client, "[系统] 该用户已被房间封禁，请先解封。");
                        else if (it->second.members.count(approveUser)) SendPacket(client, "[系统] 该用户已是房间成员。");
                        else if (quietJoin) {
                            it->second.pending.erase(approveUser); it->second.members.insert(approveUser);
                            g_active_rooms[approveUser].insert(first);
                            SendToUser(approveUser, "[系统] 房主已将你静默加入房间 " + first + "，已自动进入。");
                            SendPacket(client, "[系统] 已静默加入 " + approveUser + " 到房间 " + first + ".");
                        } else if (it->second.pending.count(approveUser)) {
                            it->second.pending.erase(approveUser); it->second.members.insert(approveUser);
                            g_active_rooms[approveUser].insert(first);
                            SendToUser(approveUser, "[系统] 你的加入申请已通过，已加入房间 " + first + "，已自动进入。");
                        } else SendPacket(client, "[系统] 没有该用户的待审批申请；可使用 -qj 静默加入。");
                    }
                    else if (prefix == "{/roomreject:") {
                        if (it->second.pending.erase(second)) SendToUser(second, "[系统] 你加入房间 " + first + " 的申请已被拒绝。");
                        else SendPacket(client, "[系统] 没有该用户的待审批申请。");
                    }
                    else if (prefix == "{/roomkick:") {
                        if (second == it->second.owner) SendPacket(client, "[系统] 无法踢出房主。");
                        else if (it->second.members.erase(second)) { g_active_rooms[second].erase(first); SendToUser(second, "[系统] 你已被房间 " + first + " 踢出。"); }
                        else SendPacket(client, "[系统] 该用户不是房间成员。");
                    }
                    else if (prefix == "{/roomban:") {
                        if (second == it->second.owner) SendPacket(client, "[系统] 无法封禁房主。");
                        else { it->second.members.erase(second); it->second.pending.erase(second); it->second.banned.insert(second); g_active_rooms[second].erase(first); SendToUser(second, "[系统] 你已被房间封禁：" + first + "; 无法收发房间消息。"); }
                    }
                    else {
                        if (it->second.banned.erase(second)) SendToUser(second, "[系统] 你已被房间解封：" + first + "; 可以重新申请加入。");
                        else SendPacket(client, "[系统] 该用户没有被房间封禁。");
                    }
                }
            }
            continue;
        }

        if (msg == "{/userlist}") {
            std::lock_guard<std::mutex> lock(g_mutex);
            std::string list = "[系统] 在线用户：";
            bool firstUser = true;
            for (const auto& user : g_online_users) { if (!firstUser) list += ", "; list += user.first; firstUser = false; }
            SendPacket(client, list);
            continue;
        }

        std::string targetUser;
        std::string privateImage;
        if (ParsePrivateImagePacket(msg, targetUser, privateImage)) {
            RoutePrivate(targetUser, "[来自" + clientName + "的图片]{/img:" + privateImage + "}", client); continue;
        }
        std::string roomImageRoom, roomImageData;
        if (ParseRoomImagePacket(msg, roomImageRoom, roomImageData)) {
            std::lock_guard<std::mutex> lock(g_mutex);
            auto it = g_rooms.find(roomImageRoom);
            if (it == g_rooms.end()) SendPacket(client, "[系统] 房间不存在。");
            else if (it->second.banned.count(clientName)) SendPacket(client, "[系统] 你已被该房间封禁，无法发送图片。");
            else if (!it->second.members.count(clientName)) SendPacket(client, "[系统] 你不是该房间成员，无法发送图片。");
            else for (const auto& u : it->second.members)
                if (u != clientName)
                    SendToUser(u, "[来自房间" + roomImageRoom + "用户" + clientName + "的图片]{/img:" + roomImageData + "}");
            continue;
        }
        std::string publicImage;
        if (ParseImagePacket(msg, publicImage)) { SendPacket(client, "[系统] 请进入房间后发送房间图片。"); continue; }
        std::string privateContent;
        if (ParsePrivatePacket(msg, targetUser, privateContent)) { RoutePrivate(targetUser, "[来自" + clientName + "的消息]" + privateContent, client); continue; }

        SendPacket(client, "[系统] 普通消息仅允许在已加入房间内发送，请先申请并进入房间。");
    }

    std::lock_guard<std::mutex> lock(g_mutex);
    g_clients.erase(std::remove(g_clients.begin(), g_clients.end(), client), g_clients.end());
    g_online_users.erase(clientName);
    g_active_rooms.erase(clientName);
    for (auto& room : g_rooms) { room.second.members.erase(clientName); room.second.pending.erase(clientName); }
    closesocket(client);
    std::cout << "[-] Client disconnected: " << clientName << std::endl;
}

int main() {
#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN); // Ignore broken-pipe signals to prevent server crashes
#endif

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif
    SOCKET server_sock = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in server_addr{};
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(8888);
    bind(server_sock, (sockaddr*)&server_addr, sizeof(server_addr));
    listen(server_sock, SOMAXCONN);
    std::cout << "[TellUs Server] Listening on port 8888..." << std::endl;

    std::thread acceptThread([&]() {
        while (true) {
            SOCKET client_sock = accept(server_sock, nullptr, nullptr);
            if (client_sock != INVALID_SOCKET) {
                std::lock_guard<std::mutex> lock(g_mutex);
                g_clients.push_back(client_sock);
                std::cout << "[+] New client connected" << std::endl;
                std::thread(HandleClient, client_sock).detach();
            }
        }
    });
    acceptThread.detach();

    Repl();
    closesocket(server_sock);
#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}