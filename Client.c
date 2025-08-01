#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>

#define SERVER_IP "192.168.0.101"   // 서버 IP (라즈베리파이 IP)
#define SERVER_PORT 9190
#define BUF_SIZE 512

int main() {
    int sock;
    struct sockaddr_in serv_addr;
    char buffer[BUF_SIZE];
    ssize_t n;

    // 1. 소켓 생성
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("socket");
        exit(1);
    }

    // 2. 서버 주소 설정
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(SERVER_PORT);
    if (inet_pton(AF_INET, SERVER_IP, &serv_addr.sin_addr) <= 0) {
        perror("inet_pton");
        close(sock);
        exit(1);
    }

    // 3. 서버에 연결 요청
    if (connect(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        perror("connect");
        close(sock);
        exit(1);
    }

    printf("[TCP] Connected to server %s:%d\n", SERVER_IP, SERVER_PORT);

    // 4. 데이터 수신 루프
    while ((n = read(sock, buffer, BUF_SIZE - 1)) > 0) {
        buffer[n] = '\0';

        // EMERGENCY 메시지 감지 및 강조 출력
        if (strstr(buffer, "EMERGENCY!!!") != NULL) {
            printf("\033[1;31m%s\033[0m", buffer);  // 빨간색, 굵은 글씨
        } else {
            printf("%s", buffer);
        }
        fflush(stdout);
    }

    if (n == 0) {
        printf("[TCP] Server closed the connection.\n");
    } else {
        perror("read");
    }

    close(sock);
    return 0;
}