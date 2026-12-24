/* N-body benchmark after the Computer Language Benchmarks Game rules.
   Five bodies advanced in fixed time steps; energies print scaled by 1e9. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* Keep every multiply and add rounded separately so all ports agree bit for bit. */
#pragma STDC FP_CONTRACT OFF

#define BODY_COUNT 5
#define DEFAULT_STEPS 1000
#define TIME_STEP 0.01
#define ENERGY_SCALE 1000000000.0

static const double PI = 3.141592653589793;
static const double DAYS_PER_YEAR = 365.24;

typedef struct {
    double x, y, z, vx, vy, vz, mass;
} Body;

static void initial_bodies(Body *bodies) {
    double solar_mass = (4.0 * PI) * PI;
    Body initial[BODY_COUNT] = {
        {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, solar_mass},
        {4.84143144246472090, -1.16032004402742839, -0.103622044471123109,
         1.66007664274403694e-3 * DAYS_PER_YEAR, 7.69901118419740425e-3 * DAYS_PER_YEAR,
         -6.90460016972063023e-5 * DAYS_PER_YEAR, 9.54791938424326609e-4 * solar_mass},
        {8.34336671824457987, 4.12479856412430479, -0.403523417114321381,
         -2.76742510726862411e-3 * DAYS_PER_YEAR, 4.99852801234917238e-3 * DAYS_PER_YEAR,
         2.30417297573763929e-5 * DAYS_PER_YEAR, 2.85885980666130812e-4 * solar_mass},
        {12.8943695621391310, -15.1111514016986312, -0.223307578892655734,
         2.96460137564761618e-3 * DAYS_PER_YEAR, 2.37847173959480950e-3 * DAYS_PER_YEAR,
         -2.96589568540237556e-5 * DAYS_PER_YEAR, 4.36624404335156298e-5 * solar_mass},
        {15.3796971148509165, -25.9193146099879641, 0.179258772950371181,
         2.68067772490389322e-3 * DAYS_PER_YEAR, 1.62824170038242295e-3 * DAYS_PER_YEAR,
         -9.51592254519715870e-5 * DAYS_PER_YEAR, 5.15138902046611451e-5 * solar_mass},
    };
    for (int i = 0; i < BODY_COUNT; i++) bodies[i] = initial[i];
}

static void offset_momentum(Body *bodies) {
    double solar_mass = (4.0 * PI) * PI;
    double px = 0.0, py = 0.0, pz = 0.0;
    for (int i = 0; i < BODY_COUNT; i++) {
        px = px + (bodies[i].vx * bodies[i].mass);
        py = py + (bodies[i].vy * bodies[i].mass);
        pz = pz + (bodies[i].vz * bodies[i].mass);
    }
    bodies[0].vx = -px / solar_mass;
    bodies[0].vy = -py / solar_mass;
    bodies[0].vz = -pz / solar_mass;
}

static void advance(Body *bodies, double dt) {
    for (int i = 0; i < BODY_COUNT; i++) {
        for (int j = i + 1; j < BODY_COUNT; j++) {
            double dx = bodies[i].x - bodies[j].x;
            double dy = bodies[i].y - bodies[j].y;
            double dz = bodies[i].z - bodies[j].z;
            double squared = ((dx * dx) + (dy * dy)) + (dz * dz);
            double magnitude = dt / (squared * sqrt(squared));
            double first_pull = bodies[i].mass * magnitude;
            double second_pull = bodies[j].mass * magnitude;
            bodies[i].vx = bodies[i].vx - (dx * second_pull);
            bodies[i].vy = bodies[i].vy - (dy * second_pull);
            bodies[i].vz = bodies[i].vz - (dz * second_pull);
            bodies[j].vx = bodies[j].vx + (dx * first_pull);
            bodies[j].vy = bodies[j].vy + (dy * first_pull);
            bodies[j].vz = bodies[j].vz + (dz * first_pull);
        }
    }
    for (int i = 0; i < BODY_COUNT; i++) {
        bodies[i].x = bodies[i].x + (dt * bodies[i].vx);
        bodies[i].y = bodies[i].y + (dt * bodies[i].vy);
        bodies[i].z = bodies[i].z + (dt * bodies[i].vz);
    }
}

static double energy(const Body *bodies) {
    double total = 0.0;
    for (int i = 0; i < BODY_COUNT; i++) {
        double speed_squared = ((bodies[i].vx * bodies[i].vx) + (bodies[i].vy * bodies[i].vy))
                               + (bodies[i].vz * bodies[i].vz);
        total = total + ((0.5 * bodies[i].mass) * speed_squared);
        for (int j = i + 1; j < BODY_COUNT; j++) {
            double dx = bodies[i].x - bodies[j].x;
            double dy = bodies[i].y - bodies[j].y;
            double dz = bodies[i].z - bodies[j].z;
            double distance = sqrt(((dx * dx) + (dy * dy)) + (dz * dz));
            total = total - ((bodies[i].mass * bodies[j].mass) / distance);
        }
    }
    return total;
}

int main(int argc, char **argv) {
    long long steps = argc > 1 ? atoll(argv[1]) : DEFAULT_STEPS;
    Body bodies[BODY_COUNT];
    initial_bodies(bodies);
    offset_momentum(bodies);
    printf("nbody energy before: %lld\n", (long long)round(energy(bodies) * ENERGY_SCALE));
    for (long long step = 0; step < steps; step++) advance(bodies, TIME_STEP);
    printf("nbody energy after: %lld\n", (long long)round(energy(bodies) * ENERGY_SCALE));
    return 0;
}
