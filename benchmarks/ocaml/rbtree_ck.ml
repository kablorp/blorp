(* Persistent red-black tree with Okasaki's insertion, after the `rbtree-ck`
   benchmark of the Perceus paper: the same inserts as `rbtree`, but every
   F-th version of the tree is kept alive in a list, so most of each new path
   shares subtrees with a kept version. *)

type color = Red | Black

type tree =
  | Leaf
  | Node of color * tree * int * bool * tree

let balance color left key value right =
  match color, left, right with
  | Black, Node (Red, Node (Red, a, xk, xv, b), yk, yv, c), _
  | Black, Node (Red, a, xk, xv, Node (Red, b, yk, yv, c)), _ ->
    Node (Red, Node (Black, a, xk, xv, b), yk, yv, Node (Black, c, key, value, right))
  | Black, _, Node (Red, Node (Red, b, yk, yv, c), zk, zv, d)
  | Black, _, Node (Red, b, yk, yv, Node (Red, c, zk, zv, d)) ->
    Node (Red, Node (Black, left, key, value, b), yk, yv, Node (Black, c, zk, zv, d))
  | _ -> Node (color, left, key, value, right)

let rec insert_below tree key value =
  match tree with
  | Leaf -> Node (Red, Leaf, key, value, Leaf)
  | Node (color, left, node_key, node_value, right) ->
    if key < node_key then balance color (insert_below left key value) node_key node_value right
    else if key > node_key then balance color left node_key node_value (insert_below right key value)
    else Node (color, left, key, value, right)

let insert tree key value =
  match insert_below tree key value with
  | Node (_, left, node_key, node_value, right) -> Node (Black, left, node_key, node_value, right)
  | Leaf -> Leaf

let rec count_true tree total =
  match tree with
  | Leaf -> total
  | Node (_, left, _, value, right) ->
    let with_left = count_true left total in
    count_true right (if value then with_left + 1 else with_left)

let int_arg index default =
  if Array.length Sys.argv > index then
    try int_of_string Sys.argv.(index) with Failure _ -> default
  else default

let () =
  let n = int_arg 1 10 in
  let every = int_arg 2 5 in
  let tree = ref Leaf in
  let kept = ref [] in
  for key = n downto 1 do
    tree := insert !tree key (key mod 10 = 0);
    if key mod every = 0 then kept := !tree :: !kept
  done;
  Printf.printf "rbtree_ck count: %d trees: %d\n" (count_true !tree 0) (List.length !kept)
