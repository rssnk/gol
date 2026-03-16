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

#define INPUT_BUF_CAP 256

#define ROWS 32
#define COLS 32

#define CELL_FREQ_FAC .33

#define DEFAULT_FPS 10
#define MAX_FPS 60
#define MIN_FPS 3

#define UPPER_BLOCK_CHAR "▀"
#define LOWER_BLOCK_CHAR "▄"
#define FULL_BLOCK_CHAR  "█"

#define DEAD_RGB  "0;0;0"
#define ALIVE_RGB "64;240;32"

#define BG_SEQ    "\033[48;2;"DEAD_RGB"m"
#define ALIVE_SEQ "\033[38;2;"ALIVE_RGB"m"
#define END_SEQ   "\033[0m"

#define ONE_ALIVE_SEQ_FMT BG_SEQ ALIVE_SEQ "%s" END_SEQ
#define TWO_DEAD_ROWS_SEQ BG_SEQ " " END_SEQ

#define QUIT_CHAR       'q'
#define RESET_CHAR      'r'
#define SPEED_UP_CHAR   'u'
#define SPEED_DOWN_CHAR 'd'
#define VERBOSE_CHAR    'v'

typedef struct {
    pthread_mutex_t mut;
    char command;
    bool quit;
    bool verbose;
    bool reset;
    uint fps;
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
    for (size_t i = 0; i < rows; i += 2) {
        for (size_t j = 0; j < cols; j++) {
            bool upper = buf[i * cols + j];
            bool lower = buf[(i + 1) * cols + j];

            if (upper && lower) {
                printf(ONE_ALIVE_SEQ_FMT, FULL_BLOCK_CHAR);
            } else if (upper) {
                printf(ONE_ALIVE_SEQ_FMT, UPPER_BLOCK_CHAR);
            } else if (lower) {
                printf(ONE_ALIVE_SEQ_FMT, LOWER_BLOCK_CHAR);
            } else {
                printf(TWO_DEAD_ROWS_SEQ);
            }
        }
        putchar('\n');
    }
}

bool get_cell(size_t rows, size_t cols, const bool *field, int row, int col) {
    if ((size_t) row == rows) row = 0;
    if ((size_t) col == cols) col = 0;
    if (row < 0) row = rows - 1;
    if (col < 0) col = cols - 1;
    return field[row * cols + col];
}

uint count_neighbours(size_t rows, size_t cols, const bool *field, int row, int col) {
    uint neighbours = 0;
    for (int y = -1; y < 2; y++) {
        for (int x = -1; x < 2; x++) {
            if (get_cell(rows, cols, field, (y + row), (x + col))) {
                neighbours++;
            }
        }
    }
    if (field[row * cols + col]) neighbours--;
    return neighbours;
}

void *process_input(void *arg) {
    game_state *input = (game_state*)arg;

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

        char command = buf[n-1];

        pthread_mutex_lock(&input->mut);

        input->command = command;
        switch (command) {
        case QUIT_CHAR:    input->quit = true;    break;
        case VERBOSE_CHAR: input->verbose = true; break;
        case RESET_CHAR:   input->reset = true;   break;
        case SPEED_UP_CHAR:
            if (input->fps < MAX_FPS) input->fps += 2;
            break;
        case SPEED_DOWN_CHAR:
            if (input->fps > MIN_FPS) input->fps -= 2;
            break;
        }

        pthread_mutex_unlock(&input->mut);

        if (input->quit) break;
    }

    return NULL;
}

int main(void) {
    srand(time(NULL) + getpid());

    // hide the cursor
    printf("\033[?25l");

    // saving current term state and disabling canonical mode and echo
    struct termios oldt, newt;
    tcgetattr(STDIN_FILENO, &oldt);
    newt = oldt;
    newt.c_lflag &= ~(ICANON | ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &newt);

    game_state state = {
        .fps = DEFAULT_FPS
    };
    pthread_mutex_init(&state.mut, NULL);

    pthread_t input_th;
    if (pthread_create(&input_th, NULL, process_input, &state) != 0) return 1;

    bool front[ROWS*COLS] = {0};
    bool back[ROWS*COLS]  = {0};

    fill_field(ROWS, COLS, front);
    memcpy(back, front, ROWS*COLS);

    bool verbose = false;
    bool reset = false;
    uint fps;
    char command;

    display(ROWS, COLS, front);
    while (true) {
        pthread_mutex_lock(&state.mut);

        if (state.quit) {
            pthread_mutex_unlock(&state.mut);
            break;
        }
        fps = state.fps;
        verbose = state.verbose;
        command = state.command;
        reset = state.reset;
        state.reset = false;

        pthread_mutex_unlock(&state.mut);

        if (reset) {
            fill_field(ROWS, COLS, front);
            memcpy(back, front, ROWS*COLS);
        }

        for (int i = 0; i < ROWS; i++) {
            for (int j = 0; j < COLS; j++) {
                bool cell = front[i * COLS + j];
                uint neighbours = count_neighbours(ROWS, COLS, front, i, j);
                if (neighbours < 2  && cell)  back[i * COLS + j] = false;
                if (neighbours > 3  && cell)  back[i * COLS + j] = false;
                if (neighbours == 3 && !cell) back[i * COLS + j] = true;
            }
        }
        memcpy(front, back, ROWS*COLS);

        // clear screen
        printf("\033[%dF", ROWS/2);
        display(ROWS, COLS, front);

        if (verbose) printf("key %c fps %3d", command == 0 ? ' ' : command, fps);
        else printf("\033[2K"); // clears line

        usleep(((uint)(1000/fps)) * 1000);
    }

    // reset terminal attributes
    tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    // re-enable cursor
    printf("\n\033[?25h");

    return 0;
}
