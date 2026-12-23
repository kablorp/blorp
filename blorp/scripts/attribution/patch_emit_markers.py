#!/usr/bin/env python3
"""Patch a SCRATCH copy of blorp/src so emit marks the source of every RC operation.

Measures nothing itself. It makes a marker compiler: the compiler built from the
patched copy writes the same C as the normal compiler plus `/*RC:...*/` comments,
and `run` proves that stripping them reproduces the normal C byte for byte.
Never run it on the repository's own blorp/src.

Usage: patch_emit_markers.py SCRATCH_SRC_DIR   (a copy of blorp/src)

How it survives changes to emit. The patch touches emit.brp in as few places as
it can, and none of them depends on how emit writes C, except that the list
emitter puts the operations on their lines by calling emit's `append_operation_lines`
(a rename fails the marked build, as a rename of the two names below does):
  - It replaces `append_ownership_operations` whole, keeping the signature it finds,
    with a loop that marks each operation by its position in the list.
  - It renames `append_ownership_operation` and puts a marking wrapper with the same
    signature in its place, for its one caller outside an operation list: `append_loop`,
    with a loop's entry acquisitions (checked).
  - It writes one table of owner kinds at the top of every function body, read from
    the blocks that ownership itself publishes (`own.ownership_blocks`), not from
    the places where emit declares values.
  - Two one-line edits import the ownership types the markers name and put the
    table into the body.
The replaced functions' parameters are read from their signatures, and every check
that could drift (an anchor, a signature, the number of callers) stops the patch
with what it expected.

The markers come from ownership's own operation kinds:
  /*RC:B A <reason> <source> <pair> <owner>*/ ... /*RC:E*/   an AcquireOwner
  /*RC:B D <owner> <partner>*/ ... /*RC:E*/                  a DropOwner
  /*RC:K <owner> <kind>*/                    an owner that no acquisition creates
Every owner a drop names has an A or a K marker in its function; instrument_rc.py fails
otherwise, so no drop has a defaulted origin. K kinds: parameter, call_result,
constructed, list_suffix, string_literal, other (definitions), and, for owners that
control edges create, input_owner (an arm's input), join_output, loop_output and
loop_header.

Reasons for an AcquireOwner. ASSUMPTION: ownership inserts an acquisition directly
before the operation it serves (stored payloads and call arguments precede their
definition; a projection's acquisition directly follows its read; a block's returned
values are acquired at its end), so the reason is read from the neighbouring
operations after skipping other acquisitions, drops and reuse releases:
  projection      the previous operation is the ReadRecordFieldDefinition it acquires
  call            the next definition is a call
  stored          the next definition constructs a record, variant or list or captures
  other_definition  the next definition is anything else
  before_control  the next operation is an ExecuteJoin or ExecuteLoop
  block_end       no operation follows: a returned or yielded borrowed value
  loop_entry      a loop's entry acquisitions, which emit writes outside any list
<source> is the borrow's source: parameter, owner, payload or static. <pair> is `pair`
when the same operation list acquires from an owner and then drops that owner with at
most one definition between them (a move candidate: a move would replace both), else
`solo`. A drop's <partner> is the reason of such an acquisition that precedes it, or
`none`; pairs that straddle operation lists are not seen. A ReleaseForReuse ends both
scans: it discharges its owner as a drop does, but it is not marked (below), so an
acquisition paired with one would have no measured drop beside it.

Not marked: a ReleaseForReuse. Its `blorp_*_reuse_N` helper is not one that
instrument_rc.py tags, so its count operations are attributed by that script's rules
for other runtime calls, whatever a marker said.
"""
import re
import sys
import textwrap

SINGLE = "append_ownership_operation"
LIST = "append_ownership_operations"
UNMARKED = "rc_unmarked_" + SINGLE
RESULT = "Result[String, Diagnostic]"
# The one caller of the single-operation emitter besides the list emitter, and the
# operation it must pass: a loop's entry acquisitions, which the wrapper marks
# `loop_entry`. Any other caller needs its own marker reason first.
LOOP_ENTRY_CALLER = "append_loop"
LOOP_ENTRY_OPERATION = "AcquireOwner("

MARKER_FUNCTIONS = """
-- Scratch attribution marker: why an AcquireOwner exists, from its neighbours.
private pure func rc_reason_before_definition(operations: List[OwnershipOperation], index: Int) -> String:
    match operations.get(index):
        Some(AcquireOwner(_, _, _)): rc_reason_before_definition(operations, index + 1)
        Some(DropOwner(_, _)): rc_reason_before_definition(operations, index + 1)
        Some(ReleaseForReuse(_, _, _)): rc_reason_before_definition(operations, index + 1)
        Some(PushFrame(_)): rc_reason_before_definition(operations, index + 1)
        Some(PopFrame(_)): rc_reason_before_definition(operations, index + 1)
        Some(DefineValue(definition)):
            match definition.operation:
                CallDefinition(_, _) | InvokeCallableDefinition(_, _): "call"
                ConstructRecordDefinition(_, _, _) | ConstructDefinition(_, _, _) | ConstructListDefinition(_) | CapturedCallableDefinition(_, _): "stored"
                _: "other_definition"
        Some(ExecuteJoin(_)): "before_control"
        Some(ExecuteLoop(_)): "before_control"
        None: "block_end"


private pure func rc_reason(operations: List[OwnershipOperation], position: Int, borrowed_value: Int) -> String:
    var projected: Bool = False
    if position > 0:
        match operations.get(position - 1):
            Some(DefineValue(definition)):
                match definition.operation:
                    ReadRecordFieldDefinition(_, _): projected = definition.id.value_number() == borrowed_value
                    _: void
            _: void
    if projected:
        "projection"
    else:
        rc_reason_before_definition(operations, position + 1)


private pure func rc_source_name(source: BorrowSource) -> String:
    match source:
        ParameterBorrow(_): "parameter"
        OwnerBorrow(_): "owner"
        PayloadBorrow(_): "payload"
        StaticBorrow: "static"


-- True when only acquisitions, drops and at most `definitions_left` definitions
-- separate the operation at `index` from a drop of `owner`: the pair
-- "acquire from owner, then drop owner" that a move would replace.
private pure func rc_drops_owner_after(operations: List[OwnershipOperation], index: Int, owner: Int, definitions_left: Int) -> Bool:
    match operations.get(index):
        Some(DropOwner(dropped, _)):
            if dropped.owner_number() == owner:
                True
            else:
                rc_drops_owner_after(operations, index + 1, owner, definitions_left)
        Some(AcquireOwner(_, _, _)): rc_drops_owner_after(operations, index + 1, owner, definitions_left)
        Some(PushFrame(_)): rc_drops_owner_after(operations, index + 1, owner, definitions_left)
        Some(PopFrame(_)): rc_drops_owner_after(operations, index + 1, owner, definitions_left)
        Some(DefineValue(_)):
            if definitions_left > 0:
                rc_drops_owner_after(operations, index + 1, owner, definitions_left - 1)
            else:
                False
        _: False


-- The reason of the acquisition from `owner` that precedes `index` (skipping acquisitions,
-- drops and at most `definitions_left` definitions), or "none".
private pure func rc_partner_reason(operations: List[OwnershipOperation], index: Int, owner: Int, definitions_left: Int) -> String:
    if index < 0:
        "none"
    else:
        match operations.get(index):
            Some(AcquireOwner(_, borrowed, _)):
                match borrowed.source:
                    OwnerBorrow(source):
                        if source.owner_number() == owner:
                            rc_reason(operations, index, borrowed.value.value_number())
                        else:
                            rc_partner_reason(operations, index - 1, owner, definitions_left)
                    _: rc_partner_reason(operations, index - 1, owner, definitions_left)
            Some(DropOwner(_, _)): rc_partner_reason(operations, index - 1, owner, definitions_left)
            Some(PushFrame(_)): rc_partner_reason(operations, index - 1, owner, definitions_left)
            Some(PopFrame(_)): rc_partner_reason(operations, index - 1, owner, definitions_left)
            Some(DefineValue(_)):
                if definitions_left > 0:
                    rc_partner_reason(operations, index - 1, owner, definitions_left - 1)
                else:
                    "none"
            _: "none"


private pure func rc_acquire_pair(operations: List[OwnershipOperation], position: Int, source: BorrowSource) -> String:
    match source:
        OwnerBorrow(owner):
            if rc_drops_owner_after(operations, position + 1, owner.owner_number(), 1):
                "pair"
            else:
                "solo"
        _: "solo"


private pure func rc_marked(operations: List[OwnershipOperation], position: Int, operation: OwnershipOperation, emitted: String) -> String:
    match operation:
        AcquireOwner(owner, borrowed, _):
            reason = rc_reason(operations, position, borrowed.value.value_number())
            source = rc_source_name(borrowed.source)
            pair = rc_acquire_pair(operations, position, borrowed.source)
            "/*RC:B A ${reason} ${source} ${pair} ${owner.owner_number()}*/${emitted}/*RC:E*/"
        DropOwner(owner, _):
            partner = rc_partner_reason(operations, position - 1, owner.owner_number(), 1)
            "/*RC:B D ${owner.owner_number()} ${partner}*/${emitted}/*RC:E*/"
        _: emitted


-- Scratch attribution marker for the one caller outside an operation list:
-- `append_loop`, with a loop's entry acquisitions. The patch checks that it is
-- the only such caller and that it passes an AcquireOwner, so nothing else
-- reaches here.
private pure func rc_marked_outside_list(operation: OwnershipOperation, emitted: String) -> String:
    match operation:
        AcquireOwner(owner, borrowed, _):
            source = rc_source_name(borrowed.source)
            "/*RC:B A loop_entry ${source} solo ${owner.owner_number()}*/${emitted}/*RC:E*/"
        _: emitted


private pure func rc_definition_kind(operation: OwnedValueOperation) -> String:
    match operation:
        ParameterDefinition(_): "parameter"
        CallDefinition(_, _) | InvokeCallableDefinition(_, _): "call_result"
        ConstructRecordDefinition(_, _, _) | ConstructDefinition(_, _, _) | ConstructListDefinition(_) | CapturedCallableDefinition(_, _) | FreeCallableDefinition(_): "constructed"
        ListSuffixDefinition(_, _): "list_suffix"
        StringDefinition(_): "string_literal"
        _: "other"


private pure func rc_parameter_marker(parameter: OwnedJoinParameter, kind: String) -> String:
    match own.join_ownership(parameter):
        OwnedResult(owner): "/*RC:K ${owner.owner_number()} ${kind}*/"
        UnmanagedResult | BorrowedResult(_): ""


-- Scratch attribution marker: the kind of every owner that no acquisition creates,
-- read from the blocks ownership publishes. Acquisitions carry their own A markers.
private pure func rc_created_owners(function: OwnedFunction) -> String:
    var markers = ""

    for block in own.ownership_blocks(function.operations):
        for header in block.headers:
            markers = markers.concat(rc_parameter_marker(header.parameter, "loop_header"))

        for input in block.inputs:
            markers = markers.concat(rc_parameter_marker(input, "input_owner"))

        for operation in block.operations:
            match operation:
                DefineValue(definition):
                    match definition.result:
                        OwnedResult(owner):
                            kind = rc_definition_kind(definition.operation)
                            markers = markers.concat("/*RC:K ${owner.owner_number()} ${kind}*/")
                        UnmanagedResult | BorrowedResult(_):
                            void
                ExecuteJoin(join):
                    for parameter in [join.result].concat(join.carried):
                        markers = markers.concat(rc_parameter_marker(parameter, "join_output"))
                ExecuteLoop(loop):
                    for parameter in [loop.result].concat(loop.carried):
                        markers = markers.concat(rc_parameter_marker(parameter, "loop_output"))
                _:
                    void

    markers


"""

# (anchor, replacement): whole lines, written at their own relative indentation.
EDITS = [
    # The markers name borrow sources and result ownership (in emit's import of own).
    (
        """
        OwnedValueOperation(
        """,
        """
        BorrowSource(ParameterBorrow, OwnerBorrow, PayloadBorrow, StaticBorrow),
        ResultOwnership(UnmanagedResult, BorrowedResult, OwnedResult),
        OwnedValueOperation(
        """,
    ),
    # Every function body starts with its table of owner kinds.
    (
        """
        body ?= "".append_ownership_operations(
        """,
        """
        body ?= rc_created_owners(function).append_ownership_operations(
        """,
    ),
]


def fail(message):
    sys.exit("error: patch_emit_markers: " + message)


def lines_of(block):
    """A block's lines without their common indentation or the surrounding blank lines."""
    return textwrap.dedent(block).strip("\n").split("\n")


def anchor_pattern(anchor):
    """Match the anchor's lines in full, at any one indentation, captured as `indent`."""
    first, *rest = lines_of(anchor)
    pattern = r"^(?P<indent>[ \t]*)" + re.escape(first)
    for line in rest:
        pattern += r"\n" + (r"(?P=indent)" + re.escape(line) if line else "")
    return re.compile(pattern + "$", re.M)


def indented(block, indent):
    return "\n".join(indent + line if line else line for line in lines_of(block))


def apply_edit(text, anchor, replacement):
    matches = list(anchor_pattern(anchor).finditer(text))
    if len(matches) != 1:
        fail("anchor found %d times in emit.brp (expected 1):\n%s"
             % (len(matches), "\n".join(lines_of(anchor))))
    match = matches[0]
    return text[:match.start()] + indented(replacement, match.group("indent")) + text[match.end():]


def function_span(text, name):
    """The start and end of a top-level function: its signature line to its last body line.

    Relies on emit.brp's layout: a definition starts at column 0, its signature ends
    at the first line ending `) -> T:`, and no line of its body starts at column 0.
    A layout that breaks this gives a wrong span, which the marker build then fails
    to compile.
    """
    starts = [m.start() for m in re.finditer(r"^private pure func %s\(" % re.escape(name), text, re.M)]
    if len(starts) != 1:
        fail("found %d definitions of %s (expected 1)" % (len(starts), name))
    start = starts[0]
    # A long signature closes with `) -> T:` at column 0; the body follows it. The
    # function ends before the next line at column 0 that is not blank: the next
    # definition, or the comment above it.
    body = re.compile(r"\) -> [^\n]*:\n", re.M).search(text, start)
    if body is None:
        fail("%s has no signature end" % name)
    following = re.compile(r"^\S", re.M).search(text, body.end())
    end = following.start() if following else len(text)
    return start, start + len(text[start:end].rstrip("\n"))


def parameters(text, name):
    """A function's parameter names and the parameter list as written, from its signature."""
    start, end = function_span(text, name)
    signature = re.match(r"private pure func %s\((?P<list>.*?)\) -> %s:\n"
                         % (re.escape(name), re.escape(RESULT)), text[start:end], re.S)
    if signature is None:
        fail("%s no longer returns %s" % (name, RESULT))
    written = signature.group("list")
    return re.findall(r"(\w+)\s*:", written), written


def forwarded(name, names, first, item):
    """The arguments after the receiver: `names` without `output`, `first` renamed `item`."""
    if names[:2] != ["output", first]:
        fail("expected %s's parameters to start (output, %s), found (%s)" % (name, first, ", ".join(names[:2])))
    return ", ".join([item] + names[2:])


def list_emitter(written, arguments):
    return textwrap.dedent("""\
        private pure func %s(%s) -> %s:
            var fragments: List[String] = []
            var failure: Option[Diagnostic] = None
            var position = 0

            for operation in operations:
                match "".%s(%s):
                    Err(error):
                        failure = Some(error)
                        break
                    Ok(emitted):
                        fragments = fragments.append(rc_marked(operations, position, operation, emitted))

                position = position + 1

            match failure:
                Some(error): Err(error)
                None: Ok(output.append_operation_lines(fragments))""") % (LIST, written, RESULT, UNMARKED, arguments)


def single_emitter(written, arguments):
    return textwrap.dedent("""\
        private pure func %s(%s) -> %s:
            emitted ?= "".%s(%s)
            Ok(output.concat(rc_marked_outside_list(operation, emitted)))


        """) % (SINGLE, written, RESULT, UNMARKED, arguments)


def check_loop_entry_caller(text):
    """The single emitter's only caller outside the list emitter passes a loop's entry acquisitions."""
    list_start, list_end = function_span(text, LIST)
    loop_start, loop_end = function_span(text, LOOP_ENTRY_CALLER)
    calls = [m for m in re.finditer(r"\.%s\(\s*" % SINGLE, text) if not list_start <= m.start() < list_end]
    entry = [m for m in calls if loop_start <= m.start() < loop_end and text.startswith(LOOP_ENTRY_OPERATION, m.end())]
    if len(calls) != 1 or len(entry) != 1:
        fail("expected one call of %s outside %s, in %s and passing %s; found %d calls, %d of them so; "
             "give a new caller its own marker reason"
             % (SINGLE, LIST, LOOP_ENTRY_CALLER, LOOP_ENTRY_OPERATION, len(calls), len(entry)))


def patch(text):
    check_loop_entry_caller(text)
    single_names, single_written = parameters(text, SINGLE)
    list_names, list_written = parameters(text, LIST)
    arguments = forwarded(SINGLE, single_names, "operation", "operation")
    if forwarded(LIST, list_names, "operations", "operation") != arguments:
        fail("%s and %s no longer take the same parameters after the operation" % (LIST, SINGLE))

    start, end = function_span(text, LIST)
    text = text[:start] + list_emitter(list_written, arguments) + text[end:]
    start, _ = function_span(text, SINGLE)
    renamed = text[start:].replace("private pure func %s(" % SINGLE, "private pure func %s(" % UNMARKED, 1)
    text = (text[:start] + MARKER_FUNCTIONS.lstrip("\n") + single_emitter(single_written, arguments) + renamed)
    for anchor, replacement in EDITS:
        text = apply_edit(text, anchor, replacement)
    return text


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = sys.argv[1].rstrip("/") + "/common/codegen/emit/emit.brp"
    with open(path) as handle:
        text = handle.read()
    with open(path, "w") as handle:
        handle.write(patch(text))
    print("patched", path)


if __name__ == "__main__":
    main()
