// N-body benchmark after the Computer Language Benchmarks Game rules.
// Five bodies advanced in fixed time steps; energies print scaled by 1e9.

package main

import (
	"fmt"
	"math"
	"os"
	"strconv"
)

const (
	bodyCount    = 5
	defaultSteps = 1000
	timeStep     = 0.01
	energyScale  = 1000000000.0
	daysPerYear  = 365.24
)

type Body struct {
	x, y, z, vx, vy, vz, mass float64
}

// Go may fuse x*y+z into one rounding on some CPUs. Converting each product
// with float64 forbids that, so every port gets the same bits.
func mul(a, b float64) float64 { return float64(a * b) }

func initialBodies() []Body {
	solarMass := mul(mul(4.0, math.Pi), math.Pi)
	return []Body{
		{0, 0, 0, 0, 0, 0, solarMass},
		{4.84143144246472090, -1.16032004402742839, -0.103622044471123109,
			mul(1.66007664274403694e-3, daysPerYear), mul(7.69901118419740425e-3, daysPerYear),
			mul(-6.90460016972063023e-5, daysPerYear), mul(9.54791938424326609e-4, solarMass)},
		{8.34336671824457987, 4.12479856412430479, -0.403523417114321381,
			mul(-2.76742510726862411e-3, daysPerYear), mul(4.99852801234917238e-3, daysPerYear),
			mul(2.30417297573763929e-5, daysPerYear), mul(2.85885980666130812e-4, solarMass)},
		{12.8943695621391310, -15.1111514016986312, -0.223307578892655734,
			mul(2.96460137564761618e-3, daysPerYear), mul(2.37847173959480950e-3, daysPerYear),
			mul(-2.96589568540237556e-5, daysPerYear), mul(4.36624404335156298e-5, solarMass)},
		{15.3796971148509165, -25.9193146099879641, 0.179258772950371181,
			mul(2.68067772490389322e-3, daysPerYear), mul(1.62824170038242295e-3, daysPerYear),
			mul(-9.51592254519715870e-5, daysPerYear), mul(5.15138902046611451e-5, solarMass)},
	}
}

func offsetMomentum(bodies []Body) {
	solarMass := mul(mul(4.0, math.Pi), math.Pi)
	px, py, pz := 0.0, 0.0, 0.0
	for _, b := range bodies {
		px = px + mul(b.vx, b.mass)
		py = py + mul(b.vy, b.mass)
		pz = pz + mul(b.vz, b.mass)
	}
	bodies[0].vx = -px / solarMass
	bodies[0].vy = -py / solarMass
	bodies[0].vz = -pz / solarMass
}

func advance(bodies []Body, dt float64) {
	for i := 0; i < len(bodies); i++ {
		for j := i + 1; j < len(bodies); j++ {
			dx := bodies[i].x - bodies[j].x
			dy := bodies[i].y - bodies[j].y
			dz := bodies[i].z - bodies[j].z
			squared := (mul(dx, dx) + mul(dy, dy)) + mul(dz, dz)
			magnitude := dt / mul(squared, math.Sqrt(squared))
			firstPull := mul(bodies[i].mass, magnitude)
			secondPull := mul(bodies[j].mass, magnitude)
			bodies[i].vx = bodies[i].vx - mul(dx, secondPull)
			bodies[i].vy = bodies[i].vy - mul(dy, secondPull)
			bodies[i].vz = bodies[i].vz - mul(dz, secondPull)
			bodies[j].vx = bodies[j].vx + mul(dx, firstPull)
			bodies[j].vy = bodies[j].vy + mul(dy, firstPull)
			bodies[j].vz = bodies[j].vz + mul(dz, firstPull)
		}
	}
	for i := range bodies {
		bodies[i].x = bodies[i].x + mul(dt, bodies[i].vx)
		bodies[i].y = bodies[i].y + mul(dt, bodies[i].vy)
		bodies[i].z = bodies[i].z + mul(dt, bodies[i].vz)
	}
}

func energy(bodies []Body) float64 {
	total := 0.0
	for i := 0; i < len(bodies); i++ {
		b := bodies[i]
		speedSquared := (mul(b.vx, b.vx) + mul(b.vy, b.vy)) + mul(b.vz, b.vz)
		total = total + mul(mul(0.5, b.mass), speedSquared)
		for j := i + 1; j < len(bodies); j++ {
			dx := b.x - bodies[j].x
			dy := b.y - bodies[j].y
			dz := b.z - bodies[j].z
			distance := math.Sqrt((mul(dx, dx) + mul(dy, dy)) + mul(dz, dz))
			total = total - mul(b.mass, bodies[j].mass)/distance
		}
	}
	return total
}

func main() {
	steps := defaultSteps
	if len(os.Args) > 1 {
		if v, err := strconv.Atoi(os.Args[1]); err == nil {
			steps = v
		}
	}
	bodies := initialBodies()
	offsetMomentum(bodies)
	fmt.Printf("nbody energy before: %d\n", int64(math.Round(energy(bodies)*energyScale)))
	for step := 0; step < steps; step++ {
		advance(bodies, timeStep)
	}
	fmt.Printf("nbody energy after: %d\n", int64(math.Round(energy(bodies)*energyScale)))
}
