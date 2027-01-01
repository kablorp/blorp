(* N-body benchmark after the Computer Language Benchmarks Game rules.
   Five bodies advanced in fixed time steps; energies print scaled by 1e9. *)

type body = {
  mutable x : float;
  mutable y : float;
  mutable z : float;
  mutable vx : float;
  mutable vy : float;
  mutable vz : float;
  mass : float;
}

let pi = 3.141592653589793
let days_per_year = 365.24
let solar_mass = 4.0 *. pi *. pi
let time_step = 0.01
let energy_scale = 1000000000.0
let default_steps = 1000

let make x y z vx vy vz mass =
  { x; y; z; vx = vx *. days_per_year; vy = vy *. days_per_year;
    vz = vz *. days_per_year; mass = mass *. solar_mass }

let initial_bodies () =
  [|
    { x = 0.0; y = 0.0; z = 0.0; vx = 0.0; vy = 0.0; vz = 0.0; mass = solar_mass };
    make 4.84143144246472090 (-1.16032004402742839) (-0.103622044471123109)
      1.66007664274403694e-3 7.69901118419740425e-3 (-6.90460016972063023e-5)
      9.54791938424326609e-4;
    make 8.34336671824457987 4.12479856412430479 (-0.403523417114321381)
      (-2.76742510726862411e-3) 4.99852801234917238e-3 2.30417297573763929e-5
      2.85885980666130812e-4;
    make 12.8943695621391310 (-15.1111514016986312) (-0.223307578892655734)
      2.96460137564761618e-3 2.37847173959480950e-3 (-2.96589568540237556e-5)
      4.36624404335156298e-5;
    make 15.3796971148509165 (-25.9193146099879641) 0.179258772950371181
      2.68067772490389322e-3 1.62824170038242295e-3 (-9.51592254519715870e-5)
      5.15138902046611451e-5;
  |]

let offset_momentum bodies =
  let px = ref 0.0 and py = ref 0.0 and pz = ref 0.0 in
  Array.iter
    (fun b ->
      px := !px +. (b.vx *. b.mass);
      py := !py +. (b.vy *. b.mass);
      pz := !pz +. (b.vz *. b.mass))
    bodies;
  bodies.(0).vx <- -. !px /. solar_mass;
  bodies.(0).vy <- -. !py /. solar_mass;
  bodies.(0).vz <- -. !pz /. solar_mass

let advance bodies dt =
  let count = Array.length bodies in
  for i = 0 to count - 1 do
    for j = i + 1 to count - 1 do
      let first = bodies.(i) and second = bodies.(j) in
      let dx = first.x -. second.x in
      let dy = first.y -. second.y in
      let dz = first.z -. second.z in
      let squared = (dx *. dx) +. (dy *. dy) +. (dz *. dz) in
      let magnitude = dt /. (squared *. sqrt squared) in
      let first_pull = first.mass *. magnitude in
      let second_pull = second.mass *. magnitude in
      first.vx <- first.vx -. (dx *. second_pull);
      first.vy <- first.vy -. (dy *. second_pull);
      first.vz <- first.vz -. (dz *. second_pull);
      second.vx <- second.vx +. (dx *. first_pull);
      second.vy <- second.vy +. (dy *. first_pull);
      second.vz <- second.vz +. (dz *. first_pull)
    done
  done;
  Array.iter
    (fun b ->
      b.x <- b.x +. (dt *. b.vx);
      b.y <- b.y +. (dt *. b.vy);
      b.z <- b.z +. (dt *. b.vz))
    bodies

let energy bodies =
  let count = Array.length bodies in
  let total = ref 0.0 in
  for i = 0 to count - 1 do
    let first = bodies.(i) in
    let speed_squared =
      (first.vx *. first.vx) +. (first.vy *. first.vy) +. (first.vz *. first.vz)
    in
    total := !total +. (0.5 *. first.mass *. speed_squared);
    for j = i + 1 to count - 1 do
      let second = bodies.(j) in
      let dx = first.x -. second.x in
      let dy = first.y -. second.y in
      let dz = first.z -. second.z in
      let distance = sqrt ((dx *. dx) +. (dy *. dy) +. (dz *. dz)) in
      total := !total -. (first.mass *. second.mass /. distance)
    done
  done;
  !total

let scaled energy_value = Printf.sprintf "%.0f" (Float.round (energy_value *. energy_scale))

let () =
  let steps =
    if Array.length Sys.argv > 1 then
      (try int_of_string Sys.argv.(1) with Failure _ -> default_steps)
    else default_steps
  in
  let bodies = initial_bodies () in
  offset_momentum bodies;
  Printf.printf "nbody energy before: %s\n" (scaled (energy bodies));
  for _step = 1 to steps do
    advance bodies time_step
  done;
  Printf.printf "nbody energy after: %s\n" (scaled (energy bodies))
