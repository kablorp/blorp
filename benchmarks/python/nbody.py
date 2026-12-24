"""N-body benchmark after the Computer Language Benchmarks Game rules.

Five bodies advanced in fixed time steps; energies print scaled by 1e9.
"""

import math
import sys

PI = 3.141592653589793
DAYS_PER_YEAR = 365.24
SOLAR_MASS = 4.0 * PI * PI
TIME_STEP = 0.01
ENERGY_SCALE = 1000000000.0
DEFAULT_STEPS = 1000


class Body:
    __slots__ = ("x", "y", "z", "vx", "vy", "vz", "mass")

    def __init__(self, x, y, z, vx, vy, vz, mass):
        self.x = x
        self.y = y
        self.z = z
        self.vx = vx
        self.vy = vy
        self.vz = vz
        self.mass = mass


def make(x, y, z, vx, vy, vz, mass):
    return Body(x, y, z, vx * DAYS_PER_YEAR, vy * DAYS_PER_YEAR, vz * DAYS_PER_YEAR,
                mass * SOLAR_MASS)


def initial_bodies():
    return [
        Body(0.0, 0.0, 0.0, 0.0, 0.0, 0.0, SOLAR_MASS),
        make(4.84143144246472090, -1.16032004402742839, -0.103622044471123109,
             1.66007664274403694e-3, 7.69901118419740425e-3, -6.90460016972063023e-5,
             9.54791938424326609e-4),
        make(8.34336671824457987, 4.12479856412430479, -0.403523417114321381,
             -2.76742510726862411e-3, 4.99852801234917238e-3, 2.30417297573763929e-5,
             2.85885980666130812e-4),
        make(12.8943695621391310, -15.1111514016986312, -0.223307578892655734,
             2.96460137564761618e-3, 2.37847173959480950e-3, -2.96589568540237556e-5,
             4.36624404335156298e-5),
        make(15.3796971148509165, -25.9193146099879641, 0.179258772950371181,
             2.68067772490389322e-3, 1.62824170038242295e-3, -9.51592254519715870e-5,
             5.15138902046611451e-5),
    ]


def offset_momentum(bodies):
    px = py = pz = 0.0
    for body in bodies:
        px = px + body.vx * body.mass
        py = py + body.vy * body.mass
        pz = pz + body.vz * body.mass
    bodies[0].vx = -px / SOLAR_MASS
    bodies[0].vy = -py / SOLAR_MASS
    bodies[0].vz = -pz / SOLAR_MASS


def advance(bodies, dt):
    count = len(bodies)
    for i in range(count):
        first = bodies[i]
        for j in range(i + 1, count):
            second = bodies[j]
            dx = first.x - second.x
            dy = first.y - second.y
            dz = first.z - second.z
            squared = dx * dx + dy * dy + dz * dz
            magnitude = dt / (squared * math.sqrt(squared))
            first_pull = first.mass * magnitude
            second_pull = second.mass * magnitude
            first.vx -= dx * second_pull
            first.vy -= dy * second_pull
            first.vz -= dz * second_pull
            second.vx += dx * first_pull
            second.vy += dy * first_pull
            second.vz += dz * first_pull
    for body in bodies:
        body.x += dt * body.vx
        body.y += dt * body.vy
        body.z += dt * body.vz


def energy(bodies):
    count = len(bodies)
    total = 0.0
    for i in range(count):
        first = bodies[i]
        speed_squared = first.vx * first.vx + first.vy * first.vy + first.vz * first.vz
        total = total + 0.5 * first.mass * speed_squared
        for j in range(i + 1, count):
            second = bodies[j]
            dx = first.x - second.x
            dy = first.y - second.y
            dz = first.z - second.z
            distance = math.sqrt(dx * dx + dy * dy + dz * dz)
            total = total - first.mass * second.mass / distance
    return total


def scaled(value):
    # Halves away from zero, as C's round, not Python's banker's rounding.
    return int(math.copysign(math.floor(abs(value * ENERGY_SCALE) + 0.5), value))


def main():
    steps = int(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_STEPS
    bodies = initial_bodies()
    offset_momentum(bodies)
    print("nbody energy before: %d" % scaled(energy(bodies)))
    for _ in range(steps):
        advance(bodies, TIME_STEP)
    print("nbody energy after: %d" % scaled(energy(bodies)))


if __name__ == "__main__":
    main()
