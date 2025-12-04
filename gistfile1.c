#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <pthread.h>
#include <unistd.h>
#include <semaphore.h>
#include <sys/time.h>

#define NUM_DIR 4
#define NUM_TURNS 3
#define MAX_ZONES 3

// lane (per-direction) FIFO control
pthread_mutex_t lane_lock[NUM_DIR];
sem_t lane_sem[NUM_DIR];
int lane_count[NUM_DIR];

// 4 quadrant zone locks for collision control
// zones: 0 = NW, 1 = NE, 2 = SE, 3 = SW
pthread_mutex_t zone_lock[4];

// mapping from (direction, turn) -> which zones are used
// direction index: 0 = N, 1 = S, 2 = E, 3 = W
int move_zones[NUM_DIR][NUM_TURNS][MAX_ZONES];
int move_zone_count[NUM_DIR][NUM_TURNS];

struct timeval g_start;   // program start time for timestamps

typedef struct {
    int cid;
    double arrival_time;
    char dir_original;   // '^', 'v', '<', '>'
    char dir_target;     // '^', 'v', '<', '>'
} CarInfo;

enum {
    TURN_LEFT = 0,
    TURN_STRAIGHT = 1,
    TURN_RIGHT = 2
};

double current_time(void)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    double seconds = (now.tv_sec - g_start.tv_sec)
                   + (now.tv_usec - g_start.tv_usec) / 1000000.0;
    return seconds;
}

int dir_index(char d)
{
    if (d == '^') return 0; // North
    if (d == 'v') return 1; // South
    if (d == '>') return 2; // East
    if (d == '<') return 3; // West
    return -1;
}

int get_turn_type(char orig, char target)
{
    if (orig == '^') {
        if (target == '^') return TURN_STRAIGHT;
        if (target == '<') return TURN_LEFT;
        if (target == '>') return TURN_RIGHT;
    }
    if (orig == 'v') {
        if (target == 'v') return TURN_STRAIGHT;
        if (target == '>') return TURN_LEFT;
        if (target == '<') return TURN_RIGHT;
    }
    if (orig == '>') {
        if (target == '>') return TURN_STRAIGHT;
        if (target == '^') return TURN_LEFT;
        if (target == 'v') return TURN_RIGHT;
    }
    if (orig == '<') {
        if (target == '<') return TURN_STRAIGHT;
        if (target == 'v') return TURN_LEFT;
        if (target == '^') return TURN_RIGHT;
    }
    return TURN_STRAIGHT;
}

// set up which zones each move uses (arrays are in ascending order)
void init_move_zones(void)
{
    // clear counts
    for (int d = 0; d < NUM_DIR; d++)
        for (int t = 0; t < NUM_TURNS; t++)
            move_zone_count[d][t] = 0;

    // Zones: 0=NW,1=NE,2=SE,3=SW
    // Direction index: 0=N,1=S,2=E,3=W

    // North (^)
    // straight: {1,2}
    move_zones[0][TURN_STRAIGHT][0] = 1;
    move_zones[0][TURN_STRAIGHT][1] = 2;
    move_zone_count[0][TURN_STRAIGHT] = 2;
    // right (to East): {1}
    move_zones[0][TURN_RIGHT][0] = 1;
    move_zone_count[0][TURN_RIGHT] = 1;
    // left (to West): {1,2,3}
    move_zones[0][TURN_LEFT][0] = 1;
    move_zones[0][TURN_LEFT][1] = 2;
    move_zones[0][TURN_LEFT][2] = 3;
    move_zone_count[0][TURN_LEFT] = 3;

    // South (v)
    // straight: {3,0}
    move_zones[1][TURN_STRAIGHT][0] = 3;
    move_zones[1][TURN_STRAIGHT][1] = 0;
    move_zone_count[1][TURN_STRAIGHT] = 2;
    // right (to West): {3}
    move_zones[1][TURN_RIGHT][0] = 3;
    move_zone_count[1][TURN_RIGHT] = 1;
    // left (to East): {3,0,1}
    move_zones[1][TURN_LEFT][0] = 3;
    move_zones[1][TURN_LEFT][1] = 0;
    move_zones[1][TURN_LEFT][2] = 1;
    move_zone_count[1][TURN_LEFT] = 3;

    // East (>)
    // straight: {2,3}
    move_zones[2][TURN_STRAIGHT][0] = 2;
    move_zones[2][TURN_STRAIGHT][1] = 3;
    move_zone_count[2][TURN_STRAIGHT] = 2;
    // right (to South): {2}
    move_zones[2][TURN_RIGHT][0] = 2;
    move_zone_count[2][TURN_RIGHT] = 1;
    // left (to North): {2,3,0}
    move_zones[2][TURN_LEFT][0] = 2;
    move_zones[2][TURN_LEFT][1] = 3;
    move_zones[2][TURN_LEFT][2] = 0;
    move_zone_count[2][TURN_LEFT] = 3;

    // West (<)
    // straight: {0,1}
    move_zones[3][TURN_STRAIGHT][0] = 0;
    move_zones[3][TURN_STRAIGHT][1] = 1;
    move_zone_count[3][TURN_STRAIGHT] = 2;
    // right (to North): {0}
    move_zones[3][TURN_RIGHT][0] = 0;
    move_zone_count[3][TURN_RIGHT] = 1;
    // left (to South): {0,1,2}
    move_zones[3][TURN_LEFT][0] = 0;
    move_zones[3][TURN_LEFT][1] = 1;
    move_zones[3][TURN_LEFT][2] = 2;
    move_zone_count[3][TURN_LEFT] = 3;
}

void* Car(void *arg)
{
    CarInfo *car = (CarInfo *)arg;

    // arrival delay
    usleep((useconds_t)(car->arrival_time * 1000000));

    double t_arrive = current_time();
    printf("Time %.1f: Car %d (%c %c) arriving\n",
           t_arrive, car->cid,
           car->dir_original, car->dir_target);

    // full stop
    usleep(2 * 1000000);

    int idx = dir_index(car->dir_original);

    //  lane FIFO (stop sign queue)
    pthread_mutex_lock(&lane_lock[idx]);
    lane_count[idx]++;
    if (lane_count[idx] > 1) {
        // not at head of lane, wait
        pthread_mutex_unlock(&lane_lock[idx]);
        sem_wait(&lane_sem[idx]);
    } else {
        // first in this lane
        pthread_mutex_unlock(&lane_lock[idx]);
    }

    //  intersection collision zones 
    int turn_type = get_turn_type(car->dir_original, car->dir_target);
    int zcount = move_zone_count[idx][turn_type];
    int *zones = move_zones[idx][turn_type];

    // lock all needed zones (already in sorted order to avoid deadlock)
    for (int i = 0; i < zcount; i++) {
        pthread_mutex_lock(&zone_lock[zones[i]]);
    }

    int cross_secs;
    if (turn_type == TURN_LEFT)
        cross_secs = 5;
    else if (turn_type == TURN_RIGHT)
        cross_secs = 3;
    else
        cross_secs = 4;

    double t_cross = current_time();
    printf("Time %.1f: Car %d (%c %c) crossing\n",
           t_cross, car->cid,
           car->dir_original, car->dir_target);

    sleep(cross_secs);

    double t_exit = current_time();
    printf("Time %.1f: Car %d (%c %c) exiting\n",
           t_exit, car->cid,
           car->dir_original, car->dir_target);

    // release zones
    for (int i = 0; i < zcount; i++) {
        pthread_mutex_unlock(&zone_lock[zones[i]]);
    }

    // lane management
    pthread_mutex_lock(&lane_lock[idx]);
    lane_count[idx]--;
    if (lane_count[idx] > 0) {
        sem_post(&lane_sem[idx]);  // wake next car in lane
    }
    pthread_mutex_unlock(&lane_lock[idx]);

    pthread_exit(NULL);
}


int main(void)
{
    gettimeofday(&g_start, NULL);

    // init per-lane control
    for (int i = 0; i < NUM_DIR; i++) {
        pthread_mutex_init(&lane_lock[i], NULL);
        sem_init(&lane_sem[i], 0, 0);
        lane_count[i] = 0;
    }

    // init zone locks
    for (int z = 0; z < 4; z++) {
        pthread_mutex_init(&zone_lock[z], NULL);
    }

    init_move_zones();

    CarInfo cars[] = {
        {1, 1.1, '^', '^'},
        {2, 2.2, '^', '^'},
        {3, 3.3, '^', '<'},
        {4, 4.4, 'v', 'v'},
        {5, 5.5, 'v', '>'},
        {6, 6.6, '^', '^'},
        {7, 7.7, '>', '^'},
        {8, 8.8, '<', '^'}
    };

    int num_cars = sizeof(cars) / sizeof(CarInfo);
    pthread_t threads[num_cars];

    for (int i = 0; i < num_cars; i++) {
        pthread_create(&threads[i], NULL, Car, &cars[i]);
    }

    for (int i = 0; i < num_cars; i++) {
        pthread_join(threads[i], NULL);
    }

    return 0;
}
