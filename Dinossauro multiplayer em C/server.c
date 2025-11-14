// server.c
// Jogo de terminal: estrada 1 linha, obstáculos rolando, 2 jogadores, pula com 'w' (P1) e 'p' (P2).
// Compile: gcc server.c -o server -lpthread

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <time.h>
#include <errno.h>
#include <termios.h>
#include <fcntl.h>

#define PORT 8080
#define MAP_LEN 80            // comprimento da linha enviada
#define MAX_CLIENTS 2
#define JUMP_FRAMES 4         // quantidade de frames em que fica "no ar"
#define SEND_SIZE MAP_LEN

// Configurações de dificuldade por nível
static int obstacle_chance;   // chance de spawnar obstáculo (1 em X)
static int frame_delay;        // delay entre frames em microsegundos
static int local_mode = 0;     // 0 = rede (padrão), 1 = local (controla ambos)

static char road[MAP_LEN + 1];
static char map_buf[MAP_LEN + 1];
static int p_y[MAX_CLIENTS] = {0,0};
static int p_alive[MAX_CLIENTS] = {1,1};  // 1 = vivo, 0 = morto
static int game_over = 0;
static int winner = -1;  // -1 = ninguém, 0 ou 1 = jogador vencedor
static int clientsock[MAX_CLIENTS] = {0,0};
static pthread_mutex_t lock;

void init_road(){
    for(int i=0;i<MAP_LEN;i++) road[i]='.';
    road[MAP_LEN] = '\0';
}

void scroll_road(){
    memmove(road, road+1, MAP_LEN-1);
    road[MAP_LEN-1] = (rand() % obstacle_chance == 0) ? 'X' : '.';
    road[MAP_LEN] = '\0';
}

void check_collisions(){
    int pos1 = 5;
    int pos2 = 11;
    
    // Verifica colisão Player 1
    if(p_alive[0] && p_y[0] == 0 && road[pos1] == 'X'){
        p_alive[0] = 0;
        fprintf(stderr, "\n🔴 GAME OVER! Player 1 perdeu!\n");
        if(p_alive[1]){
            winner = 1;
            game_over = 1;
            fprintf(stderr, "🏆 Player 2 venceu!\n");
        } else {
            game_over = 1;
            fprintf(stderr, "🏁 Ambos perderam!\n");
        }
    }
    
    // Verifica colisão Player 2
    if(p_alive[1] && p_y[1] == 0 && road[pos2] == 'X'){
        p_alive[1] = 0;
        fprintf(stderr, "\n🔴 GAME OVER! Player 2 perdeu!\n");
        if(p_alive[0]){
            winner = 0;
            game_over = 1;
            fprintf(stderr, "🏆 Player 1 venceu!\n");
        } else {
            game_over = 1;
            fprintf(stderr, "🏁 Ambos perderam!\n");
        }
    }
}

void compose_map(){
    if(game_over){
        // Exibe mensagem de game over
        memset(map_buf, ' ', MAP_LEN);
        const char *msg;
        if(winner == 0){
            msg = "GAME OVER! Player 1 venceu! Player 2 perdeu!";
        } else if(winner == 1){
            msg = "GAME OVER! Player 2 venceu! Player 1 perdeu!";
        } else {
            msg = "GAME OVER! Ambos os jogadores perderam!";
        }
        int msg_len = strlen(msg);
        int start = (MAP_LEN - msg_len) / 2;
        if(start < 0) start = 0;
        memcpy(map_buf + start, msg, msg_len);
        map_buf[MAP_LEN] = '\0';
        return;
    }
    
    memcpy(map_buf, road, MAP_LEN);
    map_buf[MAP_LEN] = '\0';
    int pos1 = 5;
    int pos2 = 11;
    
    // Exibe jogadores (vivos ou mortos)
    if(p_alive[0]){
        map_buf[pos1] = (p_y[0] > 0) ? '^' : '1';
    } else {
        map_buf[pos1] = 'X';  // Marca colisão
    }
    
    if(p_alive[1]){
        map_buf[pos2] = (p_y[1] > 0) ? '^' : '2';
    } else {
        map_buf[pos2] = 'X';  // Marca colisão
    }
}

void broadcast_map(){
    pthread_mutex_lock(&lock);
    for(int i=0;i<MAX_CLIENTS;i++){
        int s = clientsock[i];
        if(s<=0) continue;
        ssize_t sent = send(s, map_buf, SEND_SIZE, MSG_NOSIGNAL);
        if(sent != SEND_SIZE){
            close(s);
            clientsock[i]=0;
            fprintf(stderr, "\n[server] cliente %d desconectado (%s)\n", i+1, strerror(errno));
        }
    }
    pthread_mutex_unlock(&lock);
}

void *accept_thread(void *arg){
    int listenfd = *(int*)arg;
    while(1){
        struct sockaddr_in cli;
        socklen_t clilen = sizeof(cli);
        int newfd = accept(listenfd, (struct sockaddr*)&cli, &clilen);
        if(newfd < 0){ usleep(50000); continue; }
        pthread_mutex_lock(&lock);
        int placed = 0;
        for(int i=0;i<MAX_CLIENTS;i++){
            if(clientsock[i]==0){
                clientsock[i]=newfd;
                placed = 1;
                fprintf(stderr, "\n[server] cliente conectado no slot %d (fd=%d)\n", i+1, newfd);
                // Envia o modo para o cliente (1 byte: '0' = rede, '1' = local)
                char mode = local_mode ? '1' : '0';
                send(newfd, &mode, 1, 0);
                break;
            }
        }
        pthread_mutex_unlock(&lock);
        if(!placed){
            const char *msg = "Server full\n";
            send(newfd, msg, strlen(msg), 0);
            close(newfd);
        }
    }
    return NULL;
}

void *recv_thread(void *arg){
    (void)arg;
    while(1){
        pthread_mutex_lock(&lock);
        for(int i=0;i<MAX_CLIENTS;i++){
            int s = clientsock[i];
            if(s<=0) continue;
            char c;
            ssize_t r = recv(s, &c, 1, MSG_DONTWAIT);
            if(r == 1){
                if(local_mode){
                    // Modo local: 'w' controla P1, 'p' controla P2
                    if((c=='w' || c=='W') && p_alive[0]){
                        if(p_y[0]==0) p_y[0] = JUMP_FRAMES;
                    }
                    if((c=='p' || c=='P') && p_alive[1]){
                        if(p_y[1]==0) p_y[1] = JUMP_FRAMES;
                    }
                } else {
                    // Modo rede: 'w' controla o jogador do cliente
                    if((c=='w' || c=='W') && p_alive[i]){
                        if(p_y[i]==0) p_y[i] = JUMP_FRAMES;
                    }
                }
            } else if(r == 0){
                close(s);
                clientsock[i]=0;
                fprintf(stderr, "\n[server] cliente %d desconectou\n", i+1);
            }
        }
        pthread_mutex_unlock(&lock);
        usleep(30000);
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

char getch_blocking(){
    struct termios oldt, newt;
    tcgetattr(STDIN_FILENO, &oldt);
    newt = oldt;
    newt.c_lflag &= ~(ICANON | ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &newt);
    char c;
    read(STDIN_FILENO, &c, 1);
    tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    return c;
}

void clear_screen(){
    printf("\033[2J\033[H");  // ANSI escape code para limpar tela e ir para topo
    fflush(stdout);
}

void show_menu(){
    clear_screen();
    printf("╔═════════════════════════════════════════════╗\n");
    printf("║      JOGO DO DINOSSAURO MULTIPLAYER - MENU  ║\n");
    printf("╚═════════════════════════════════════════════╝\n");
    printf("\n");
    printf("  MODO DE JOGO:\n");
    printf("\n");
    printf("  [1] MODO REDE (Computadores Diferentes)\n");
    printf("      - Cada terminal controla 1 jogador\n");
    printf("      - Client controla Player 1 com 'w'\n");
    printf("      - Server controla Player 2 com 'p'\n");
    printf("\n");
    printf("  [2] MODO LOCAL\n");
    printf("      - Controle os 2 jogadores em qualquer terminal\n");
    printf("      - 'w' controla Player 1\n");
    printf("      - 'p' controla Player 2\n");
    printf("\n");
    printf("  Digite 1 ou 2: ");
    fflush(stdout);
}

void show_difficulty_menu(){
    clear_screen();
    printf("╔═════════════════════════════════════════════╗\n");
    printf("║              NÍVEL DE DIFICULDADE           ║\n");
    printf("╚═════════════════════════════════════════════╝\n");
    printf("\n");
    printf("  Selecione o nível de dificuldade:\n");
    printf("\n");
    printf("  [1] FÁCIL\n");
    printf("      - Poucos obstáculos\n");
    printf("      - Velocidade normal\n");
    printf("\n");
    printf("  [2] MÉDIO\n");
    printf("      - Obstáculos normais\n");
    printf("      - Velocidade aumentada\n");
    printf("\n");
    printf("  [3] DIFÍCIL\n");
    printf("      - Muitos obstáculos\n");
    printf("      - Velocidade máxima\n");
    printf("\n");
    printf("  Digite 1, 2 ou 3: ");
    fflush(stdout);
}

void configure_difficulty(int level){
    switch(level){
        case 1: // FÁCIL
            obstacle_chance = 30;  // 1 em 30 = menos obstáculos
            frame_delay = 120000;  // 120ms = velocidade normal
            printf("\n✓ Nível FÁCIL selecionado!\n");
            break;
        case 2: // MÉDIO
            obstacle_chance = 20;  // 1 em 20 = obstáculos normais
            frame_delay = 80000;   // 80ms = mais rápido
            printf("\n✓ Nível MÉDIO selecionado!\n");
            break;
        case 3: // DIFÍCIL
            obstacle_chance = 12;  // 1 em 12 = muitos obstáculos
            frame_delay = 60000;   // 60ms = muito rápido
            printf("\n✓ Nível DIFÍCIL selecionado!\n");
            break;
        default:
            obstacle_chance = 20;
            frame_delay = 120000;
            printf("\n✓ Nível padrão selecionado.\n");
    }
}

int main(){
    srand((unsigned)time(NULL));
    pthread_mutex_init(&lock, NULL);
    
    // Menu de modo de jogo
    show_menu();
    char mode_choice;
    int valid = 0;
    while(!valid){
        mode_choice = getch_blocking();
        if(mode_choice == '1'){
            local_mode = 0;
            printf("\n✓ Modo REDE selecionado!\n");
            valid = 1;
        } else if(mode_choice == '2'){
            local_mode = 1;
            printf("\n✓ Modo LOCAL selecionado!\n");
            valid = 1;
        } else {
            printf("\nOpção inválida! Digite 1 ou 2: ");
            fflush(stdout);
        }
    }
    
    usleep(1000000); // Pausa de 1 segundo
    
    // Mostrar menu de dificuldade
    show_difficulty_menu();
    char choice;
    valid = 0;
    while(!valid){
        choice = getch_blocking();
        if(choice >= '1' && choice <= '3'){
            configure_difficulty(choice - '0');
            valid = 1;
        } else {
            printf("\nOpção inválida! Digite 1, 2 ou 3: ");
            fflush(stdout);
        }
    }
    
    printf("\nIniciando servidor...\n");
    usleep(1000000); // Pausa de 1 segundo
    
    init_road();

    int listenfd = socket(AF_INET, SOCK_STREAM, 0);
    if(listenfd < 0){ perror("socket"); return 1; }
    int on = 1;
    setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));

    struct sockaddr_in serv = {0};
    serv.sin_family = AF_INET;
    serv.sin_addr.s_addr = INADDR_ANY;
    serv.sin_port = htons(PORT);
    if(bind(listenfd, (struct sockaddr*)&serv, sizeof(serv)) < 0){ perror("bind"); return 1; }
    if(listen(listenfd, 10) < 0){ perror("listen"); return 1; }

    pthread_t at, rt;
    pthread_create(&at, NULL, accept_thread, &listenfd);
    pthread_create(&rt, NULL, recv_thread, NULL);

    // Limpar tela antes de começar o jogo
    clear_screen();
    if(local_mode){
        fprintf(stderr, "[server] Modo LOCAL! 'w' = Player 1, 'p' = Player 2, 'q' = sair\n");
    } else {
        fprintf(stderr, "[server] Modo REDE! Pressione 'p' para pular (Player 2), 'q' = sair\n");
    }
    
    while(1){
        int k = getch_noblock();
        if(k > 0){
            if(local_mode){
                // Modo local: controla ambos os jogadores
                if((k == 'w' || k == 'W') && p_alive[0]){
                    pthread_mutex_lock(&lock);
                    if(p_y[0] == 0) p_y[0] = JUMP_FRAMES;
                    pthread_mutex_unlock(&lock);
                }
                if((k == 'p' || k == 'P') && p_alive[1]){
                    pthread_mutex_lock(&lock);
                    if(p_y[1] == 0) p_y[1] = JUMP_FRAMES;
                    pthread_mutex_unlock(&lock);
                }
            } else {
                // Modo rede: controla apenas Player 2
                if((k == 'p' || k == 'P') && p_alive[1]){
                    pthread_mutex_lock(&lock);
                    if(p_y[1] == 0) p_y[1] = JUMP_FRAMES;
                    pthread_mutex_unlock(&lock);
                }
            }
            if(k == 'q' || k == 'Q'){
                fprintf(stderr, "\n[server] Encerrando...\n");
                break;
            }
        }

        pthread_mutex_lock(&lock);
        
        // Verifica colisões ANTES de compor o mapa
        if(!game_over){
            check_collisions();
        }
        
        compose_map();
        pthread_mutex_unlock(&lock);

        write(STDOUT_FILENO, "\r", 1);
        write(STDOUT_FILENO, map_buf, SEND_SIZE);
        fflush(stdout);

        broadcast_map();
        
        // Se game over, continua exibindo a mensagem mas não atualiza o jogo
        if(game_over){
            usleep(frame_delay);
            continue;
        }
        
        usleep(frame_delay);  // Usa o delay configurado pelo nível

        pthread_mutex_lock(&lock);
        for(int i=0;i<MAX_CLIENTS;i++){
            if(p_y[i] > 0) p_y[i]--;
        }
        scroll_road();
        pthread_mutex_unlock(&lock);
    }

    close(listenfd);
    pthread_mutex_destroy(&lock);
    return 0;
}