#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define ROWS 16
#define COLS 32

#define DEFAULT_FPS 10
#define MAX_FPS 60
#define MIN_FPS 3

#define CELL_FREQ_FAC .33

#define QUIT_CHAR       'q'
#define RESET_CHAR      'r'
#define SPEED_UP_CHAR   'u'
#define SPEED_DOWN_CHAR 'd'
#define VERBOSE_CHAR    'v'

#define INPUT_BUF_CAP 256

typedef struct {
    char input_char;
    pthread_mutex_t mut;
} game_state;

void fill_field(size_t rows, size_t cols, bool *field) {
    for (size_t i = 0; i < rows; i++) {
        for (size_t j = 0; j < cols; j++) {
            uint16_t rand_num;
            getrandom(&rand_num, sizeof(rand_num), 0);
            field[i * cols + j] = rand_num <= UINT16_MAX*CELL_FREQ_FAC;
        }
    }
}

void display(size_t rows, size_t cols, const bool *buf) {
    for (size_t i = 0; i < rows; i++) {
        for (size_t j = 0; j < cols; j++) {
            putchar(buf[i * cols + j] ? '*' : '.');
        }
        putchar('\n');
    }
}

bool get_cell(size_t rows, size_t cols, const bool *field, int row, int col) {
    if ((size_t) row == rows) row = 0;
    if ((size_t) col == cols) col = 0;
    if (row < 0)     row = rows - 1;
    if (col < 0)     col = cols - 1;
    return field[row * cols + col];
}

uint count_neighbours(size_t rows, size_t cols, const bool *field, int row, int col) {
    uint neighbours = 0;
    for (int x = -1; x < 2; x++) {
        for (int y = -1; y < 2; y++) {
            if (get_cell(rows, cols, field, (x + row), (y + col))) {
                neighbours++;
            }
        }
    }
    if (field[row * cols + col]) neighbours--;
    return neighbours;
}

void *poll_input(void *arg) {
    struct pollfd fd = {
        .fd = STDIN_FILENO,
        .events = POLLIN
    };

    char buf[INPUT_BUF_CAP] = {0};

    while(true) {
        if (poll(&fd, 1, -1) == -1) continue;
        ssize_t n = read(STDIN_FILENO, buf, INPUT_BUF_CAP);
        if (n == -1) continue;
        if (n == 0) break; // eof

        game_state *input = (game_state*)arg;
        pthread_mutex_lock(&input->mut);
        input->input_char = buf[n-1];
        pthread_mutex_unlock(&input->mut);

        if (buf[n-1] == QUIT_CHAR) break;
    }

    return NULL;
}

char read_input(game_state *input) {
    char c;
    pthread_mutex_lock(&input->mut);
    c = input->input_char;
    input->input_char = 0;
    pthread_mutex_unlock(&input->mut);
    return c;
}

int main(void) {
    srand(time(NULL) + getpid());

    // hide the cursor
    printf("\033[?25l");

    struct termios oldt, newt;
    tcgetattr(STDIN_FILENO, &oldt);
    newt = oldt;
    // disable canonical mode (line buffering) and echo
    // TODO what I need here
    newt.c_lflag &= ~(ICANON | ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &newt);

    game_state input = {0};
    pthread_mutex_init(&input.mut, NULL);
    pthread_t input_th;
    if (pthread_create(&input_th, NULL, poll_input, &input) != 0) return 1;

    bool front[ROWS*COLS] = {0};
    bool back[ROWS*COLS]  = {0};

    fill_field(ROWS, COLS, front);
    memcpy(back, front, ROWS*COLS);
    display(ROWS, COLS, front);

    bool quit = false;
    bool verbose = false;
    uint fps = DEFAULT_FPS;
    while (!quit) {
        char input_char = read_input(&input);
        switch (input_char) {
        case QUIT_CHAR:
            quit = true;
            break;
        case RESET_CHAR:
            fill_field(ROWS, COLS, front);
            memcpy(back, front, ROWS*COLS);
            break;
        case SPEED_UP_CHAR:
            if (fps < MAX_FPS) fps += 2;
            break;
        case SPEED_DOWN_CHAR:
            if (fps > MIN_FPS) fps -= 2;
            break;
        case VERBOSE_CHAR:
            verbose = !verbose;
            break;
        }

        for (int i = 0; i < ROWS; i++) {
            for (int j = 0; j < COLS; j++) {
                bool cell = front[i * COLS + j];
                uint neighbours = count_neighbours(ROWS, COLS, front, i, j);
                if (neighbours < 2 && cell)   back[i * COLS + j] = false;
                if (neighbours > 3 && cell)   back[i * COLS + j] = false;
                if (neighbours == 3 && !cell) back[i * COLS + j] = true;
            }
        }
        memcpy(front, back, ROWS*COLS);

        printf("\033[%dF", ROWS);
        display(ROWS, COLS, front);
        if (verbose) printf("key %c fps %3d", input_char == 0 ? ' ' : input_char, fps);
        else printf("\033[2K");

        usleep(((uint)(1000/fps)) * 1000);
    }

    // reset terminal attributes
    tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    // re-enable cursor
    printf("\n\033[?25h");
    return 0;
}
