#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <wiringPi.h>           // GPIO 제어용 라이브러리
#include <wiringSerial.h>       // 시리얼 통신용 라이브러리
#include <mysql/mysql.h>        // MySQL 연결용 라이브러리
#include <sys/socket.h>         // 소켓 프로그래밍
#include <netinet/in.h>         // IP 주소 구조체 정의
#include <arpa/inet.h>          // IP 주소 변환
#include <unistd.h>             // close(), read(), write() 등 시스템 콜

#define BUZZER_PIN   0          // GPIO 17 (WiringPi 기준 번호)
#define SERVER_PORT  9190       // TCP 서버 포트 번호

int main() {
    int fd;                      // 시리얼 포트 파일 디스크립터
    char buffer[128];            // 시리얼 입력을 저장할 버퍼
    char query[256];             // DB에 보낼 쿼리 문자열 버퍼

    // 1) 아두이노 연결된 시리얼 포트 열기
    if ((fd = serialOpen("/dev/ttyACM0", 9600)) < 0) {
        fprintf(stderr, "Unable to open serial device: %s\n", strerror(errno));
        return 1;
    }

    // 2) wiringPi 초기화 및 부저 핀 설정
    if (wiringPiSetup() == -1) {
        fprintf(stderr, "Unable to setup wiringPi: %s\n", strerror(errno));
        return 1;
    }
    pinMode(BUZZER_PIN, OUTPUT);     // 부저 핀을 출력 모드로 설정
    digitalWrite(BUZZER_PIN, LOW);  // 부저 OFF 상태로 초기화

    // 3) MySQL(MariaDB) 연결 초기화
    MYSQL *conn = mysql_init(NULL);
    if (!conn) {
        fprintf(stderr, "mysql_init() failed\n");
        return 1;
    }

    // 4) MySQL 서버에 연결
    if (!mysql_real_connect(conn, "localhost", "root", "123123", "sensorDB", 0, NULL, 0)) {
        fprintf(stderr, "DB Connection Failed: %s\n", mysql_error(conn));
        mysql_close(conn);
        return 1;
    }

    // 5) TCP 서버 소켓 생성 및 설정
    int server_fd, client_fd;
    struct sockaddr_in serv_addr, cli_addr;
    socklen_t cli_len = sizeof(cli_addr);

    server_fd = socket(AF_INET, SOCK_STREAM, 0);  // TCP 소켓 생성
    if (server_fd < 0) {
        perror("socket");
        return 1;
    }

    memset(&serv_addr, 0, sizeof(serv_addr));       // 구조체 초기화
    serv_addr.sin_family = AF_INET;                 // IPv4
    serv_addr.sin_addr.s_addr = INADDR_ANY;         // 모든 IP로부터 허용
    serv_addr.sin_port = htons(SERVER_PORT);        // 포트 설정

    // 6) 서버 주소에 바인딩
    if (bind(server_fd, (struct sockaddr*)&serv_addr, sizeof(serv_addr)) < 0) {
        perror("bind");
        close(server_fd);
        return 1;
    }

    // 7) 클라이언트 접속 대기
    if (listen(server_fd, 1) < 0) {
        perror("listen");
        close(server_fd);
        return 1;
    }

    printf("▶ Waiting for client on port %d...\n", SERVER_PORT);

    // 8) 클라이언트 연결 수락
    client_fd = accept(server_fd, (struct sockaddr*)&cli_addr, &cli_len);
    if (client_fd < 0) {
        perror("accept");
        close(server_fd);
        return 1;
    }
    printf("▶ Client connected: %s:%d\n", inet_ntoa(cli_addr.sin_addr), ntohs(cli_addr.sin_port));
    printf("📡 Listening to serial data and logging to DB & client\n");

    int idx = 0;  // 버퍼 인덱스 초기화

    // 9) 메인 루프: 시리얼 → 파싱 → 저장 → 알람 → 클라이언트 전송
    while (1) {
        // DB 연결 상태 확인 (끊어졌다면 재연결)
        if (mysql_ping(conn)) {
            fprintf(stderr, "WARNING: DB connection lost, reconnecting...\n");
            mysql_close(conn);
            conn = mysql_init(NULL);
            if (!mysql_real_connect(conn, "localhost", "root", "123123", "sensorDB", 0, NULL, 0)) {
                fprintf(stderr, "Reconnection Failed: %s\n", mysql_error(conn));
                exit(1);
            }
        }

        // 10) 시리얼 데이터 읽기
        if (serialDataAvail(fd)) {
            char c = serialGetchar(fd);

            if (c == '\n' || c == '\r') {
                if (idx == 0) continue;  // 빈 줄은 무시

                buffer[idx] = '\0';      // 문자열 종료

                // 마지막 줄바꿈 문자 제거
                while (idx > 0 && (buffer[idx-1] == '\r' || buffer[idx-1] == '\n')) buffer[--idx] = '\0';

                float temp = 0.0, humi = 0.0;

                // 11) 센서 데이터 파싱: "Temp:xx.xx,Humidity:yy.yy"
                if (sscanf(buffer, "Temp:%f,Humidity:%f", &temp, &humi) == 2) {
                    printf("Temp: %.2f°C, Humidity: %.2f%%\n", temp, humi);

                    // 클라이언트에게 온습도 데이터 전송
                    char out[128];
                    int len = snprintf(out, sizeof(out), "Temp: %.2f°C, Humidity: %.2f%%\n", temp, humi);
                    send(client_fd, out, len, 0);

                    // 12) 온도 ≥ 30 또는 습도 ≥ 70이면 경고 발생
                    if (temp >= 30.0 || humi >= 70.0) {
                        digitalWrite(BUZZER_PIN, HIGH);  // 부저 ON
                        const char *em = "EMERGENCY!!!\n";
                        printf("%s", em);                // 서버 콘솔에도 출력
                        send(client_fd, em, strlen(em), 0);  // 클라이언트에도 전송
                    } else {
                        digitalWrite(BUZZER_PIN, LOW);   // 부저 OFF
                    }

                    // 13) DB에 센서 데이터 저장
                    snprintf(query, sizeof(query),
                             "INSERT INTO sensor_data (temperature, humidity) VALUES (%.2f, %.2f)",
                             temp, humi);
                    if (mysql_query(conn, query)) {
                        fprintf(stderr, "Insert Failed: %s\n", mysql_error(conn));
                    }

                } else {
                    // 파싱 실패한 데이터는 로그 출력
                    fprintf(stderr, "Parsing failed for buffer: %s\n", buffer);
                }

                idx = 0;  // 다음 라인 수신을 위해 인덱스 초기화
            } else if (idx < sizeof(buffer) - 1) {
                buffer[idx++] = c;  // 버퍼에 문자 추가
            } else {
                idx = 0;            // 버퍼 초과 방지
            }
        }

        delay(10);  // 10ms 대기 (CPU 과부하 방지)
    }

    // 14) 프로그램 종료 시 자원 정리
    close(client_fd);
    close(server_fd);
    mysql_close(conn);

    return 0;
}