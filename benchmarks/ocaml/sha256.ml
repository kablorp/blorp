(* SHA-256 benchmark over FIPS 180-4, written from the standard's text: the
   64-byte block schedule and compression function of section 6.2, with the
   padding of section 5.1.1. OCaml's standard library has no SHA-256. Words are
   native ints masked to 32 bits. Round i hashes the buffer with round i-1's
   digest written over its first 32 bytes. *)

let default_bytes = 1048576
let default_rounds = 1
let digest_bytes = 32
let block_bytes = 64
let length_bytes = 8
let word_mask = 0xFFFFFFFF

(* The buffer's generator: a 32-bit LCG, each byte being bits 16 to 23 of the
   state after it steps. *)
let seed = 12345
let lcg_multiplier = 1664525
let lcg_increment = 1013904223
let byte_shift = 16

(* Section 4.2.2: the first 32 bits of the fractional parts of the cube roots
   of the first 64 primes. *)
let round_constants = [|
  0x428a2f98; 0x71374491; 0xb5c0fbcf; 0xe9b5dba5; 0x3956c25b; 0x59f111f1; 0x923f82a4; 0xab1c5ed5;
  0xd807aa98; 0x12835b01; 0x243185be; 0x550c7dc3; 0x72be5d74; 0x80deb1fe; 0x9bdc06a7; 0xc19bf174;
  0xe49b69c1; 0xefbe4786; 0x0fc19dc6; 0x240ca1cc; 0x2de92c6f; 0x4a7484aa; 0x5cb0a9dc; 0x76f988da;
  0x983e5152; 0xa831c66d; 0xb00327c8; 0xbf597fc7; 0xc6e00bf3; 0xd5a79147; 0x06ca6351; 0x14292967;
  0x27b70a85; 0x2e1b2138; 0x4d2c6dfc; 0x53380d13; 0x650a7354; 0x766a0abb; 0x81c2c92e; 0x92722c85;
  0xa2bfe8a1; 0xa81a664b; 0xc24b8b70; 0xc76c51a3; 0xd192e819; 0xd6990624; 0xf40e3585; 0x106aa070;
  0x19a4c116; 0x1e376c08; 0x2748774c; 0x34b0bcb5; 0x391c0cb3; 0x4ed8aa4a; 0x5b9cca4f; 0x682e6ff3;
  0x748f82ee; 0x78a5636f; 0x84c87814; 0x8cc70208; 0x90befffa; 0xa4506ceb; 0xbef9a3f7; 0xc67178f2
|]

(* Section 5.3.3: the first 32 bits of the fractional parts of the square roots
   of the first 8 primes. *)
let initial_hash = [|
  0x6a09e667; 0xbb67ae85; 0x3c6ef372; 0xa54ff53a; 0x510e527f; 0x9b05688c; 0x1f83d9ab; 0x5be0cd19
|]

let rotate_right word count =
  ((word lsr count) lor (word lsl (32 - count))) land word_mask

let schedule = Array.make 64 0

(* Section 6.2.2: folds one 64-byte block, read from [data] at [offset], into
   the eight-word state. *)
let compress state data offset =
  let byte index = Char.code (Bytes.unsafe_get data (offset + index)) in
  for t = 0 to 15 do
    schedule.(t) <-
      (byte (4 * t) lsl 24) lor (byte (4 * t + 1) lsl 16)
      lor (byte (4 * t + 2) lsl 8) lor byte (4 * t + 3)
  done;
  for t = 16 to 63 do
    let w15 = schedule.(t - 15) and w2 = schedule.(t - 2) in
    let s0 = rotate_right w15 7 lxor rotate_right w15 18 lxor (w15 lsr 3) in
    let s1 = rotate_right w2 17 lxor rotate_right w2 19 lxor (w2 lsr 10) in
    schedule.(t) <- (s1 + schedule.(t - 7) + s0 + schedule.(t - 16)) land word_mask
  done;
  let a = ref state.(0) and b = ref state.(1) and c = ref state.(2) and d = ref state.(3) in
  let e = ref state.(4) and f = ref state.(5) and g = ref state.(6) and h = ref state.(7) in
  for t = 0 to 63 do
    let big_sigma1 = rotate_right !e 6 lxor rotate_right !e 11 lxor rotate_right !e 25 in
    let choice = (!e land !f) lxor (lnot !e land word_mask land !g) in
    let first = (!h + big_sigma1 + choice + round_constants.(t) + schedule.(t)) land word_mask in
    let big_sigma0 = rotate_right !a 2 lxor rotate_right !a 13 lxor rotate_right !a 22 in
    let majority = (!a land !b) lxor (!a land !c) lxor (!b land !c) in
    let second = (big_sigma0 + majority) land word_mask in
    h := !g;
    g := !f;
    f := !e;
    e := (!d + first) land word_mask;
    d := !c;
    c := !b;
    b := !a;
    a := (first + second) land word_mask
  done;
  let add index value = state.(index) <- (state.(index) + value) land word_mask in
  add 0 !a; add 1 !b; add 2 !c; add 3 !d; add 4 !e; add 5 !f; add 6 !g; add 7 !h

let sha256 data count digest =
  let state = Array.copy initial_hash in
  let whole = count / block_bytes * block_bytes in
  let offset = ref 0 in
  while !offset < whole do
    compress state data !offset;
    offset := !offset + block_bytes
  done;
  (* Section 5.1.1: a 1 bit, zeros, then the bit length in 8 bytes, filling a
     final block, or two when fewer than 9 bytes remain free. *)
  let remaining = count - whole in
  let tail_bytes = if remaining + 1 + length_bytes <= block_bytes then block_bytes else 2 * block_bytes in
  let tail = Bytes.make tail_bytes '\000' in
  Bytes.blit data whole tail 0 remaining;
  Bytes.set tail remaining '\x80';
  let bit_length = count * 8 in
  for index = 0 to length_bytes - 1 do
    Bytes.set tail (tail_bytes - 1 - index) (Char.chr ((bit_length lsr (8 * index)) land 0xFF))
  done;
  let offset = ref 0 in
  while !offset < tail_bytes do
    compress state tail !offset;
    offset := !offset + block_bytes
  done;
  for word = 0 to 7 do
    for part = 0 to 3 do
      Bytes.set digest (4 * word + part) (Char.chr ((state.(word) lsr (24 - 8 * part)) land 0xFF))
    done
  done

let argument_or index fallback =
  if Array.length Sys.argv > index then
    (try int_of_string Sys.argv.(index) with Failure _ -> fallback)
  else fallback

let () =
  (* The chaining overwrites 32 bytes, so the buffer holds at least that. *)
  let byte_count = max (argument_or 1 default_bytes) digest_bytes in
  let rounds = argument_or 2 default_rounds in
  let buffer = Bytes.create byte_count in
  let state = ref seed in
  for index = 0 to byte_count - 1 do
    state := (!state * lcg_multiplier + lcg_increment) land word_mask;
    Bytes.unsafe_set buffer index (Char.unsafe_chr ((!state lsr byte_shift) land 0xFF))
  done;
  let digest = Bytes.create digest_bytes in
  sha256 buffer byte_count digest;
  for _round = 2 to rounds do
    Bytes.blit digest 0 buffer 0 digest_bytes;
    sha256 buffer byte_count digest
  done;
  Printf.printf "sha256 bytes: %d rounds: %d\n" byte_count rounds;
  print_string "sha256 digest: ";
  Bytes.iter (fun byte -> Printf.printf "%02x" (Char.code byte)) digest;
  print_newline ()
