(* Base64 benchmark over RFC 4648 section 4: standard alphabet, padded with '='.
   Written from the RFC's text; OCaml's standard library has no base64. The
   encoder and decoder are the plain three-bytes-to-four-digits form. *)

let default_bytes = 1000001
let default_rounds = 1

(* The buffer's generator: a 32-bit LCG, each byte being bits 16 to 23 of the
   state after it steps. *)
let seed = 12345
let lcg_multiplier = 1664525
let lcg_increment = 1013904223
let state_mask = 0xFFFFFFFF
let byte_shift = 16

let fnv_offset = 0xcbf29ce484222325L
let fnv_prime = 0x100000001b3L

let invalid = 255
let alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"

let generate count =
  let values = Bytes.create count in
  let state = ref seed in
  for index = 0 to count - 1 do
    state := (!state * lcg_multiplier + lcg_increment) land state_mask;
    Bytes.unsafe_set values index (Char.unsafe_chr ((!state lsr byte_shift) land 0xFF))
  done;
  values

let fnv1a values count =
  let hash = ref fnv_offset in
  for index = 0 to count - 1 do
    hash := Int64.mul (Int64.logxor !hash (Int64.of_int (Char.code (Bytes.get values index)))) fnv_prime
  done;
  !hash

(* Writes the padded text and returns its length. *)
let encode data count text =
  let out = ref 0 in
  let put digit =
    Bytes.unsafe_set text !out digit;
    incr out
  in
  let byte index = Char.code (Bytes.unsafe_get data index) in
  let index = ref 0 in
  while !index + 3 <= count do
    let group = (byte !index lsl 16) lor (byte (!index + 1) lsl 8) lor byte (!index + 2) in
    put alphabet.[(group lsr 18) land 63];
    put alphabet.[(group lsr 12) land 63];
    put alphabet.[(group lsr 6) land 63];
    put alphabet.[group land 63];
    index := !index + 3
  done;
  let remaining = count - !index in
  if remaining = 1 then begin
    let group = byte !index lsl 16 in
    put alphabet.[(group lsr 18) land 63];
    put alphabet.[(group lsr 12) land 63];
    put '=';
    put '='
  end else if remaining = 2 then begin
    let group = (byte !index lsl 16) lor (byte (!index + 1) lsl 8) in
    put alphabet.[(group lsr 18) land 63];
    put alphabet.[(group lsr 12) land 63];
    put alphabet.[(group lsr 6) land 63];
    put '='
  end;
  !out

(* Decodes well-formed padded text; returns the byte count, or -1 for text the
   encoder cannot have written. *)
let decode text length values data =
  if length mod 4 <> 0 then -1
  else begin
    let out = ref 0 in
    let failed = ref false in
    let index = ref 0 in
    while (not !failed) && !index < length do
      let group = ref 0 and digits = ref 0 in
      for place = 0 to 3 do
        let character = Bytes.unsafe_get text (!index + place) in
        let value = values.(Char.code character) in
        if character = '=' then begin
          if !index + 4 <> length || place < 2 then failed := true;
          group := !group lsl 6
        end else if value = invalid then failed := true
        else begin
          group := (!group lsl 6) lor value;
          incr digits
        end
      done;
      Bytes.unsafe_set data !out (Char.unsafe_chr ((!group lsr 16) land 0xFF));
      incr out;
      if !digits >= 3 then begin
        Bytes.unsafe_set data !out (Char.unsafe_chr ((!group lsr 8) land 0xFF));
        incr out
      end;
      if !digits = 4 then begin
        Bytes.unsafe_set data !out (Char.unsafe_chr (!group land 0xFF));
        incr out
      end;
      index := !index + 4
    done;
    if !failed then -1 else !out
  end

let argument_or index fallback =
  if Array.length Sys.argv > index then
    (try int_of_string Sys.argv.(index) with Failure _ -> fallback)
  else fallback

let () =
  let byte_count = argument_or 1 default_bytes in
  let rounds = argument_or 2 default_rounds in
  let original = generate byte_count in
  let decoded = Bytes.create (byte_count + 3) in
  let text = Bytes.create (4 * ((byte_count + 2) / 3) + 1) in
  let values = Array.make 256 invalid in
  String.iteri (fun digit character -> values.(Char.code character) <- digit) alphabet;
  let text_length = ref 0 and decoded_count = ref 0 and verified = ref 0 in
  for _round = 1 to rounds do
    text_length := encode original byte_count text;
    let count = decode text !text_length values decoded in
    decoded_count := if count < 0 then 0 else count;
    if count = byte_count && Bytes.sub decoded 0 count = original then incr verified
  done;
  Printf.printf "base64 bytes: %d rounds: %d\n" byte_count rounds;
  Printf.printf "base64 encoded length: %d\n" !text_length;
  Printf.printf "base64 encoded checksum: %Ld\n" (fnv1a text !text_length);
  Printf.printf "base64 decoded checksum: %Ld\n" (fnv1a decoded !decoded_count);
  Printf.printf "base64 verified rounds: %d\n" !verified
