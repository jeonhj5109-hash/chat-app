/*
 * 채팅 서버 (C++ 버전)
 * -----------------------------------------
 * 여러 클라이언트가 동시에 접속해서
 * 한 명이 메시지를 보내면 나머지 전원에게 전달(broadcast)되는 구조입니다.
 *
 * 소켓 자체는 운영체제(POSIX) API를 그대로 쓰지만,
 * 스레드/뮤텍스/문자열/컨테이너는 C++ 표준 라이브러리를 사용합니다.
 *
 * 컴파일: g++ server.cpp -o server -std=c++17 -pthread
 * 실행:   ./server
 */

#include <iostream>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <algorithm>
#include <cstring>
#include <unistd.h>
#include <arpa/inet.h>

constexpr int PORT = 9000;
constexpr int BUF_SIZE = 1024;

// 클라이언트 1명의 정보를 담는 구조체
struct Client {
    int fd;
    std::string nickname;
};

std::vector<Client> clients;
std::mutex clients_mutex;

/*
 * 접속자 전체(보낸 사람 제외)에게 메시지를 뿌리는 함수
 */
void broadcast(const std::string &message, int sender_fd) {
    std::lock_guard<std::mutex> lock(clients_mutex);
    for (const auto &c : clients) {
        if (c.fd != sender_fd) {
            write(c.fd, message.c_str(), message.size());
        }
    }
}

/*
 * 클라이언트 목록에서 특정 fd 제거
 */
void remove_client(int fd) {
    std::lock_guard<std::mutex> lock(clients_mutex);
    clients.erase(
        std::remove_if(clients.begin(), clients.end(),
                        [fd](const Client &c) { return c.fd == fd; }),
        clients.end());
}

/*
 * 클라이언트 1명을 전담하는 함수 (스레드로 실행됨)
 */
void handle_client(int client_fd) {
    char buffer[BUF_SIZE];

    // 1. 가장 먼저 닉네임을 받음
    int len = read(client_fd, buffer, BUF_SIZE - 1);
    if (len <= 0) {
        close(client_fd);
        return;
    }
    buffer[len] = '\0';
    std::string nickname(buffer);

    // 2. 클라이언트 목록에 등록
    {
        std::lock_guard<std::mutex> lock(clients_mutex);
        clients.push_back({client_fd, nickname});
    }

    std::cout << "[+] " << nickname << " 접속 (fd=" << client_fd << ")\n";
    broadcast("[알림] " + nickname + " 님이 입장했습니다.", client_fd);

    // 3. 메시지 수신 루프
    while ((len = read(client_fd, buffer, BUF_SIZE - 1)) > 0) {
        buffer[len] = '\0';
        std::string formatted = "[" + nickname + "]: " + buffer;
        std::cout << formatted << "\n";
        broadcast(formatted, client_fd);
    }

    // 4. 연결 종료 처리
    remove_client(client_fd);
    broadcast("[알림] " + nickname + " 님이 퇴장했습니다.", client_fd);
    std::cout << "[-] " << nickname << " 퇴장 (fd=" << client_fd << ")\n";

    close(client_fd);
}

int main() {
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("socket 생성 실패");
        return 1;
    }

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORT);

    if (bind(server_fd, (sockaddr *)&address, sizeof(address)) < 0) {
        perror("bind 실패");
        return 1;
    }

    if (listen(server_fd, 10) < 0) {
        perror("listen 실패");
        return 1;
    }

    std::cout << "채팅 서버 시작. 포트 " << PORT << "번에서 대기 중...\n";

    while (true) {
        sockaddr_in client_addr{};
        socklen_t addr_len = sizeof(client_addr);
        int client_fd = accept(server_fd, (sockaddr *)&client_addr, &addr_len);
        if (client_fd < 0) {
            perror("accept 실패");
            continue;
        }

        // 클라이언트 1명당 스레드 하나 생성
        // detach()로 넘기면 스레드가 알아서 끝나고 자원도 자동 정리됨
        std::thread(handle_client, client_fd).detach();
    }

    close(server_fd);
    return 0;
}
