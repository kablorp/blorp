(* Mandelbrot benchmark after the Computer Language Benchmarks Game rules, run
   on one thread: an N by N bitmap of the set over [-1.5, 0.5] by [-1, 1], at
   most 50 iterations of z = z^2 + c per pixel, 8 pixels per byte with the first
   pixel in the high bit and zero padding at the end of each row. It prints the
   size, the number of set pixels and a 32-bit FNV-1a checksum of the packed
   bytes instead of writing the PBM file. *)

let max_iterations = 50
let escape_radius_squared = 4.0
let default_size = 200
let pixels_per_byte = 8
let fnv_offset_basis = 2166136261
let fnv_prime = 16777619
let hash_mask = 0xFFFFFFFF

let stays_bounded cr ci =
  let zr = ref 0.0 and zi = ref 0.0 in
  let zr_squared = ref 0.0 and zi_squared = ref 0.0 in
  let bounded = ref true in
  let i = ref 0 in
  while !bounded && !i < max_iterations do
    zi := (2.0 *. !zr *. !zi) +. ci;
    zr := (!zr_squared -. !zi_squared) +. cr;
    zr_squared := !zr *. !zr;
    zi_squared := !zi *. !zi;
    if !zr_squared +. !zi_squared > escape_radius_squared then bounded := false;
    incr i
  done;
  !bounded

let bit_count byte =
  let rec go n count = if n = 0 then count else go (n lsr 1) (count + (n land 1)) in
  go byte 0

let fnv_step hash byte = ((hash lxor byte) * fnv_prime) land hash_mask

let () =
  let size =
    if Array.length Sys.argv > 1 then
      (try int_of_string Sys.argv.(1) with Failure _ -> default_size)
    else default_size
  in
  let size_float = float_of_int size in
  let set_pixels = ref 0 in
  let hash = ref fnv_offset_basis in
  for y = 0 to size - 1 do
    let ci = (2.0 *. float_of_int y /. size_float) -. 1.0 in
    let packed = ref 0 and in_byte = ref 0 in
    for x = 0 to size - 1 do
      let cr = (2.0 *. float_of_int x /. size_float) -. 1.5 in
      packed := (!packed lsl 1) lor (if stays_bounded cr ci then 1 else 0);
      incr in_byte;
      if !in_byte = pixels_per_byte then begin
        set_pixels := !set_pixels + bit_count !packed;
        hash := fnv_step !hash !packed;
        packed := 0;
        in_byte := 0
      end
    done;
    if !in_byte > 0 then begin
      packed := (!packed lsl (pixels_per_byte - !in_byte)) land 0xFF;
      set_pixels := !set_pixels + bit_count !packed;
      hash := fnv_step !hash !packed
    end
  done;
  Printf.printf "mandelbrot size: %d\n" size;
  Printf.printf "mandelbrot set pixels: %d\n" !set_pixels;
  Printf.printf "mandelbrot checksum: %d\n" !hash
