/*
 * 채팅 클라이언트 (C++ 버전)
 * -----------------------------------------
 * 접속 직후 닉네임을 입력받아 서버로 전송하고,
 * 메인 스레드는 키보드 입력을, 별도 스레드는 서버 메시지 수신을 담당합니다.
 *
 * 컴파일: g++ client.cpp -o client -std=c++17 -pthread
 * 실행:   ./client
 * 종료:   /quit 입력
 */

#include <iostream>
#include <string>
#include <thread>
#include <cstring>
#include <unistd.h>
#include <arpa/inet.h>

constexpr const char *SERVER_IP = "127.0.0.1";
constexpr int PORT = 9000;
constexpr int BUF_SIZE = 1024;

int sock;

/*
 * 서버로부터 오는 메시지를 계속 받아서 출력하는 함수 (별도 스레드에서 실행)
 */
void receive_handler() {
    char buffer[BUF_SIZE];
    int len;

    while ((len = read(sock, buffer, BUF_SIZE - 1)) > 0) {
        buffer[len] = '\0';
        std::cout << "\r" << buffer << "\n> " << std::flush;
    }

    std::cout << "\n서버와의 연결이 끊어졌습니다. Enter를 눌러 종료하세요.\n";
}

int main() {
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("socket 생성 실패");
        return 1;
    }

    sockaddr_in server_addr{};
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(PORT);
    if (inet_pton(AF_INET, SERVER_IP, &server_addr.sin_addr) <= 0) {
        perror("IP 주소 변환 실패");
        return 1;
    }

    if (connect(sock, (sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("서버 연결 실패");
        return 1;
    }

    std::cout << "사용할 닉네임을 입력하세요: ";
    std::string nickname;
    std::getline(std::cin, nickname);
    if (nickname.empty()) nickname = "익명";

    write(sock, nickname.c_str(), nickname.size());

    std::cout << "서버(" << SERVER_IP << ":" << PORT << ")에 '" << nickname
              << "' 님으로 접속했습니다. (종료: /quit)\n";

    // 수신 전용 스레드 시작 (메인과 독립적으로 계속 돌아감)
    std::thread(receive_handler).detach();

    // 메인 스레드는 키보드 입력을 받아서 서버로 전송
    std::string message;
    while (true) {
        std::cout << "> " << std::flush;
        if (!std::getline(std::cin, message)) break;

        if (message.empty()) continue;
        if (message == "/quit") break;

        write(sock, message.c_str(), message.size());
    }

    close(sock);
    std::cout << "연결을 종료합니다.\n";
    return 0;
}
