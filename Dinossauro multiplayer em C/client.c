// client.c
// Compile: gcc client.c -o client -lpthread
// Usa tecla 'w' sem Enter (raw mode) e recebe MAP_LEN bytes do servidor

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <termios.h>
#include <fcntl.h>
#include <errno.h>

#define PORT 8080
#define MAP_LEN 80

int sockfd;
int local_mode = 0;  // 0 = rede, 1 = local

void *recv_thread(void *arg){
    (void)arg;
    char buf[MAP_LEN + 1];
    
    // Primeiro, recebe o modo de jogo do servidor
    char mode;
    ssize_t r = recv(sockfd, &mode, 1, 0);
    if(r == 1){
        local_mode = (mode == '1') ? 1 : 0;
        if(local_mode){
            fprintf(stderr, "[client] Modo LOCAL! 'w' = Player 1, 'p' = Player 2\n");
        } else {
            fprintf(stderr, "[client] Modo REDE! 'w' = Player 1\n");
        }
    }
    
    while(1){
        ssize_t got = 0;
        while(got < MAP_LEN){
            r = recv(sockfd, buf + got, MAP_LEN - got, 0);
            if(r <= 0){
                fprintf(stderr, "\n[client] conexão encerrada (%s)\n", strerror(errno));
                exit(0);
            }
            got += r;
        }
        buf[MAP_LEN] = '\0';
        printf("\r%s", buf);
        fflush(stdout);
    }
    return NULL;
}

int getch_noblock(){
    struct termios oldt, newt;
    int ch = -1;
    tcgetattr(STDIN_FILENO, &oldt);
    newt = oldt;
    newt.c_lflag &= ~(ICANON | ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &newt);
    int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
    char c;
    ssize_t r = read(STDIN_FILENO, &c, 1);
    if(r == 1) ch = (int)c;
    tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    fcntl(STDIN_FILENO, F_SETFL, flags);
    return ch;
}

int main(int argc, char **argv){
    (void)argc;
    (void)argv;
    
    struct sockaddr_in serv;
    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if(sockfd < 0){ perror("socket"); return 1; }
    
    serv.sin_family = AF_INET;
    serv.sin_port = htons(PORT);
    serv.sin_addr.s_addr = inet_addr("127.0.0.1"); // troque se servidor remoto
    
    if(connect(sockfd, (struct sockaddr*)&serv, sizeof(serv)) < 0){
        perror("connect");
        return 1;
    }
    
    pthread_t rt;
    pthread_create(&rt, NULL, recv_thread, NULL);
    
    printf("[client] conectado. Aguardando modo de jogo...\n");
    
    // Aguarda um pouco para receber o modo
    usleep(100000);
    
    while(1){
        int k = getch_noblock();
        if(k > 0){
            if(local_mode){
                // Modo local: envia 'w' para P1 e 'p' para P2
                if(k == 'w' || k == 'W'){
                    send(sockfd, "w", 1, 0);
                } else if(k == 'p' || k == 'P'){
                    send(sockfd, "p", 1, 0);
                } else if(k == 'q' || k == 'Q'){
                    break;
                }
            } else {
                // Modo rede: envia apenas 'w' para controlar P1
                if(k == 'w' || k == 'W'){
                    send(sockfd, "w", 1, 0);
                } else if(k == 'q' || k == 'Q'){
                    break;
                }
            }
        }
        usleep(30000);
    }
    
    close(sockfd);
    return 0;
}