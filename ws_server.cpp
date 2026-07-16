/*
 * 웹소켓 채팅 서버 (C++ 버전, 외부 라이브러리 없이 구현)
 * -----------------------------------------------------
 * 브라우저(JS)가 WebSocket으로 접속하면:
 * 1. HTTP 핸드셰이크 처리 (SHA1 + Base64)
 * 2. 이후 텍스트 프레임을 읽고/쓰고 하면서 채팅 broadcast
 *
 * 컴파일: g++ ws_server.cpp -o ws_server -std=c++17 -pthread
 * 실행:   ./ws_server
 */

#include <iostream>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <algorithm>
#include <cstring>
#include <cstdint>
#include <unistd.h>
#include <arpa/inet.h>

constexpr int PORT = 9001;
constexpr int BUF_SIZE = 4096;

/* ===================== SHA1 구현 (공개 도메인 알고리즘) ===================== */
struct SHA1_CTX {
    uint32_t state[5];
    uint32_t count[2];
    unsigned char buffer[64];
};

#define ROL(v,s) (((v)<<(s)) | ((v)>>(32-(s))))

static void SHA1Transform(uint32_t state[5], const unsigned char buffer[64]) {
    uint32_t a,b,c,d,e,w[80];
    for (int i=0;i<16;i++)
        w[i]=(buffer[i*4]<<24)|(buffer[i*4+1]<<16)|(buffer[i*4+2]<<8)|(buffer[i*4+3]);
    for (int i=16;i<80;i++)
        w[i]=ROL(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);

    a=state[0]; b=state[1]; c=state[2]; d=state[3]; e=state[4];

    for (int i=0;i<80;i++) {
        uint32_t f,k;
        if (i<20){ f=(b&c)|((~b)&d); k=0x5A827999; }
        else if (i<40){ f=b^c^d; k=0x6ED9EBA1; }
        else if (i<60){ f=(b&c)|(b&d)|(c&d); k=0x8F1BBCDC; }
        else { f=b^c^d; k=0xCA62C1D6; }
        uint32_t temp = ROL(a,5)+f+e+k+w[i];
        e=d; d=c; c=ROL(b,30); b=a; a=temp;
    }
    state[0]+=a; state[1]+=b; state[2]+=c; state[3]+=d; state[4]+=e;
}

static void SHA1Init(SHA1_CTX *ctx) {
    ctx->state[0]=0x67452301; ctx->state[1]=0xEFCDAB89; ctx->state[2]=0x98BADCFE;
    ctx->state[3]=0x10325476; ctx->state[4]=0xC3D2E1F0;
    ctx->count[0]=ctx->count[1]=0;
}

static void SHA1Update(SHA1_CTX *ctx, const unsigned char *data, uint32_t len) {
    uint32_t i, j = (ctx->count[0]>>3) & 63;
    if ((ctx->count[0]+=len<<3) < (len<<3)) ctx->count[1]++;
    ctx->count[1]+= (len>>29);
    uint32_t partLen = 64-j;
    if (len >= partLen) {
        memcpy(&ctx->buffer[j], data, partLen);
        SHA1Transform(ctx->state, ctx->buffer);
        for (i=partLen; i+63<len; i+=64) SHA1Transform(ctx->state, &data[i]);
        j=0;
    } else i=0;
    memcpy(&ctx->buffer[j], &data[i], len-i);
}

static void SHA1Final(unsigned char digest[20], SHA1_CTX *ctx) {
    unsigned char finalcount[8];
    for (int i=0;i<8;i++)
        finalcount[i]=(unsigned char)((ctx->count[(i>=4)?0:1] >> ((3-(i&3))*8)) & 255);
    unsigned char c = 0200;
    SHA1Update(ctx, &c, 1);
    while ((ctx->count[0]&504)!=448) { c=0000; SHA1Update(ctx,&c,1); }
    SHA1Update(ctx, finalcount, 8);
    for (int i=0;i<20;i++)
        digest[i]=(unsigned char)((ctx->state[i>>2]>>((3-(i&3))*8))&255);
}

/* ===================== Base64 인코딩 ===================== */
static std::string base64_encode(const unsigned char *in, int in_len) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    int i = 0;
    while (i < in_len) {
        uint32_t octet_a = i < in_len ? in[i++] : 0;
        uint32_t octet_b = i < in_len ? in[i++] : 0;
        uint32_t octet_c = i < in_len ? in[i++] : 0;
        uint32_t triple = (octet_a<<16)+(octet_b<<8)+octet_c;
        out += tbl[(triple>>18)&0x3F];
        out += tbl[(triple>>12)&0x3F];
        out += tbl[(triple>>6)&0x3F];
        out += tbl[triple&0x3F];
    }
    int mod = in_len % 3;
    if (mod) {
        out[out.size()-1] = '=';
        if (mod == 1) out[out.size()-2] = '=';
    }
    return out;
}

/* ===================== 웹소켓 핸드셰이크 ===================== */
constexpr const char *WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

bool do_handshake(int fd) {
    char req[BUF_SIZE];
    int len = read(fd, req, BUF_SIZE - 1);
    if (len <= 0) return false;
    req[len] = '\0';

    std::string request(req);
    auto key_pos = request.find("Sec-WebSocket-Key: ");
    if (key_pos == std::string::npos) return false;
    key_pos += strlen("Sec-WebSocket-Key: ");
    auto key_end = request.find("\r\n", key_pos);
    if (key_end == std::string::npos) return false;

    std::string client_key = request.substr(key_pos, key_end - key_pos);
    std::string combined = client_key + WS_GUID;

    unsigned char digest[20];
    SHA1_CTX ctx;
    SHA1Init(&ctx);
    SHA1Update(&ctx, (unsigned char*)combined.data(), combined.size());
    SHA1Final(digest, &ctx);

    std::string accept_key = base64_encode(digest, 20);

    std::string response =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: " + accept_key + "\r\n\r\n";

    write(fd, response.c_str(), response.size());
    return true;
}

/* ===================== 웹소켓 프레임 송수신 ===================== */

void ws_send(int fd, const std::string &msg) {
    size_t len = msg.size();
    unsigned char header[10];
    int header_len = 0;

    header[0] = 0x81; // FIN=1, opcode=0x1 (텍스트)

    if (len <= 125) {
        header[1] = (unsigned char)len;
        header_len = 2;
    } else if (len <= 65535) {
        header[1] = 126;
        header[2] = (len >> 8) & 0xFF;
        header[3] = len & 0xFF;
        header_len = 4;
    } else {
        return; // 이 데모에서는 초대형 메시지 미지원
    }

    write(fd, header, header_len);
    write(fd, msg.data(), len);
}

// 반환값: 수신한 텍스트 길이 (0 이하면 연결 종료/에러)
int ws_recv(int fd, char *out, int out_size) {
    unsigned char header[2];
    int r = read(fd, header, 2);
    if (r <= 0) return -1;

    int opcode = header[0] & 0x0F;
    bool masked = (header[1] & 0x80) != 0;
    uint64_t payload_len = header[1] & 0x7F;

    if (payload_len == 126) {
        unsigned char ext[2];
        read(fd, ext, 2);
        payload_len = (ext[0]<<8) | ext[1];
    } else if (payload_len == 127) {
        return -1; // 초대형 프레임 미지원
    }

    unsigned char mask[4] = {0,0,0,0};
    if (masked) read(fd, mask, 4);

    if (payload_len >= (uint64_t)out_size) payload_len = out_size - 1;

    uint64_t received = 0;
    while (received < payload_len) {
        int n = read(fd, out + received, payload_len - received);
        if (n <= 0) return -1;
        received += n;
    }

    if (masked) {
        for (uint64_t i = 0; i < received; i++) out[i] ^= mask[i % 4];
    }
    out[received] = '\0';

    if (opcode == 0x8) return -1; // close 프레임
    return (int)received;
}

/* ===================== 채팅 서버 로직 ===================== */

struct Client {
    int fd;
    std::string nickname;
};

std::vector<Client> clients;
std::mutex clients_mutex;

void broadcast(const std::string &message, int sender_fd) {
    std::lock_guard<std::mutex> lock(clients_mutex);
    for (const auto &c : clients) {
        if (c.fd != sender_fd) ws_send(c.fd, message);
    }
}

void remove_client(int fd) {
    std::lock_guard<std::mutex> lock(clients_mutex);
    clients.erase(
        std::remove_if(clients.begin(), clients.end(),
                        [fd](const Client &c) { return c.fd == fd; }),
        clients.end());
}

void handle_client(int fd) {
    if (!do_handshake(fd)) {
        close(fd);
        return;
    }

    char buffer[BUF_SIZE];

    int len = ws_recv(fd, buffer, BUF_SIZE);
    if (len <= 0) { close(fd); return; }
    std::string nickname(buffer);

    {
        std::lock_guard<std::mutex> lock(clients_mutex);
        clients.push_back({fd, nickname});
    }

    std::cout << "[+] " << nickname << " 접속\n";
    broadcast("[알림] " + nickname + " 님이 입장했습니다.", fd);

    while ((len = ws_recv(fd, buffer, BUF_SIZE)) > 0) {
        std::string formatted = "[" + nickname + "]: " + buffer;
        std::cout << formatted << "\n";
        broadcast(formatted, fd);
    }

    remove_client(fd);
    broadcast("[알림] " + nickname + " 님이 퇴장했습니다.", fd);
    std::cout << "[-] " << nickname << " 퇴장\n";

    close(fd);
}

int main() {
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORT);

    bind(server_fd, (sockaddr*)&address, sizeof(address));
    listen(server_fd, 10);

    std::cout << "웹소켓 채팅 서버 시작. 포트 " << PORT << "번에서 대기 중...\n";

    while (true) {
        sockaddr_in client_addr{};
        socklen_t addr_len = sizeof(client_addr);
        int client_fd = accept(server_fd, (sockaddr*)&client_addr, &addr_len);
        if (client_fd < 0) continue;

        std::thread(handle_client, client_fd).detach();
    }

    close(server_fd);
    return 0;
}
