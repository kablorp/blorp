let is_space c = c = ' ' || c = '\t' || c = '\n'

let read_file path =
  let channel = open_in_bin path in
  let text = really_input_string channel (in_channel_length channel) in
  close_in channel;
  text

let () =
  let text = read_file Sys.argv.(Array.length Sys.argv - 1) in
  let size = String.length text in
  let counts : (string, int) Hashtbl.t = Hashtbl.create 65536 in
  let total = ref 0 in
  let position = ref 0 in
  while !position < size do
    while !position < size && is_space (String.unsafe_get text !position) do
      incr position
    done;
    let start = !position in
    while !position < size && not (is_space (String.unsafe_get text !position)) do
      incr position
    done;
    if !position > start then begin
      let word = String.lowercase_ascii (String.sub text start (!position - start)) in
      incr total;
      match Hashtbl.find_opt counts word with
      | Some count -> Hashtbl.replace counts word (count + 1)
      | None -> Hashtbl.add counts word 1
    end
  done;
  let ranked = Hashtbl.fold (fun word count acc -> (word, count) :: acc) counts [] in
  let ranked =
    List.sort
      (fun (word_a, count_a) (word_b, count_b) ->
        if count_a <> count_b then compare count_b count_a else compare word_a word_b)
      ranked
  in
  Printf.printf "word_count words: %d distinct: %d\n" !total (Hashtbl.length counts);
  List.iteri
    (fun index (word, count) -> if index < 10 then Printf.printf "%d %s\n" count word)
    ranked
