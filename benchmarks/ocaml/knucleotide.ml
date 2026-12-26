(* k-nucleotide, written from the Computer Language Benchmarks Game's rules,
   single threaded: count every k-mer of the ">THREE" sequence in a Hashtbl.
   Percentages are integer arithmetic so every port prints the same digits. *)

let read_file path =
  let channel = open_in_bin path in
  let text = really_input_string channel (in_channel_length channel) in
  close_in channel;
  text

let find_from text start target =
  let size = String.length text in
  let rec go position =
    if position >= size then -1
    else if text.[position] = target then position
    else go (position + 1)
  in
  go start

let find_header text =
  let marker = ">THREE" in
  let limit = String.length text - String.length marker in
  let rec go position =
    if position > limit then -1
    else if String.sub text position (String.length marker) = marker then position
    else go (position + 1)
  in
  go 0

let count_kmers sequence k =
  let counts : (string, int) Hashtbl.t = Hashtbl.create 65536 in
  for start = 0 to String.length sequence - k do
    let key = String.sub sequence start k in
    match Hashtbl.find_opt counts key with
    | Some count -> Hashtbl.replace counts key (count + 1)
    | None -> Hashtbl.add counts key 1
  done;
  counts

let print_frequencies sequence k =
  let counts = count_kmers sequence k in
  let total = String.length sequence - k + 1 in
  let ranked = Hashtbl.fold (fun key count acc -> (key, count) :: acc) counts [] in
  let ranked =
    List.sort
      (fun (key_a, count_a) (key_b, count_b) ->
        if count_a <> count_b then compare count_b count_a else compare key_a key_b)
      ranked
  in
  List.iter
    (fun (key, count) ->
      (* count / total as thousandths of a percent, rounded half up *)
      let scaled = ((count * 200000) + total) / (2 * total) in
      Printf.printf "%s %d.%03d\n" key (scaled / 1000) (scaled mod 1000))
    ranked;
  print_newline ()

let () =
  let text = read_file Sys.argv.(Array.length Sys.argv - 1) in
  let header = find_header text in
  let body =
    if header < 0 then ""
    else
      let newline = find_from text header '\n' in
      if newline < 0 then ""
      else String.sub text (newline + 1) (String.length text - newline - 1)
  in
  let buffer = Buffer.create (String.length body) in
  String.iter (fun c -> if c <> '\n' then Buffer.add_char buffer (Char.uppercase_ascii c)) body;
  let sequence = Buffer.contents buffer in
  print_frequencies sequence 1;
  print_frequencies sequence 2;
  List.iter
    (fun kmer ->
      let counts = count_kmers sequence (String.length kmer) in
      let count = match Hashtbl.find_opt counts kmer with Some c -> c | None -> 0 in
      Printf.printf "%d\t%s\n" count kmer)
    [ "GGT"; "GGTA"; "GGTATT"; "GGTATTTTAATT"; "GGTATTTTAATTTATAGT" ]
