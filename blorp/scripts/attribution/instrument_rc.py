#!/usr/bin/env python3
"""Count every reference-count operation in Blorp generated C, by kind and by source.

Scratch measurement only: it rewrites a copy of the generated C and never touches
the repository. The instrumented program counts operations in plain integers, so
it is valid only because the compiler is single-threaded.

Usage:
  instrument_rc.py --kinds IN.c OUT.c
      Count by kind (record, list, union, string) and direction. Needs no markers;
      this is the uninstrumented total the tagged counts must sum to.
  instrument_rc.py --tagged MARKED.c OUT.c CATEGORIES.tsv
      Also count by source and by the Blorp function responsible. MARKED.c is the
      output of the marker compiler (patch_emit_markers.py); CATEGORIES.tsv
      receives the category names in tag order.
The instrumented program writes `kind direction function category count` rows to
the file named by $BLORP_RC_OUT when it exits (--kinds: `kind direction count`).

What is counted. The runtime changes every object's count through four macros,
`blorp_size_count_add`, `blorp_size_count_subtract`, `blorp_record_count_add` and
`blorp_record_count_subtract`, and each use of one is one atomic operation. Each use
inside a function body is wrapped to bump a counter; the macros' own definitions are
preprocessor lines, which are not counted. The kind is the containing helper's, not
the macro's: a boxed union counts through the record macros.

How a source is known. Every call of a dup or drop helper becomes
`(blorp_rc_tag = T, helper)(...)`, so the count operation at the top of the helper
counts under T. The tag packs the Blorp function number N of `blorp_f_N` above six
category bits. T depends on where the call sits:
  - inside a marker region of a user function: the region's reason and borrow source
    (acquire:reason:source), or, for a drop, the origin of the dropped owner
    (drop:origin; an owner no marker created is an error). `+pair` marks an acquisition
    the markers saw partnered with a drop, and `+pair:REASON` a drop whose partner
    acquisition had that reason;
  - in a drop helper that has its own count operation, after that operation, or in
    a release helper (`blorp_record_release_N` and its List and union kin), which a
    drop helper or the deep release (`blorp_release_dispatch`) calls once the count
    is zero: the helper frees its children (cascade:record|list|union). The dispatch
    has no rule of its own; it passes the caller's tag on, and the release helper
    replaces its category;
  - in a list helper (get, append, ...): runtime_list:<operation>;
  - in a helper with no count operation of its own (an unboxed union, an inline
    record, the String release that calls `blorp_string_release_counted`): the tag
    its caller set, saved on entry and restored before each call, so one
    Blorp-level acquisition stays one acquisition.
Calls of other runtime functions set only the function bits. A runtime "function" that
the normal build defines as a function-like macro, such as `blorp_string_literal_acquire`,
expands in its caller, so its calls are left alone and count under the caller's tag. A
call of a helper in a user function outside every marker region counts as `unmarked`;
the report states it.

Which macros the normal build defines. The generated C holds both branches of
`#if BLORP_MEMORY_DIAGNOSTICS`, and several names are a function in one and a macro in
the other, so the text alone cannot say which definition the counted program keeps.
The C preprocessor can: `cc -E -dM` lists the macros of the normal build (the
diagnostics flag unset, so 0), and both rules that depend on a name being a macro use
that list.

The shared empty List's owner count exists only in diagnostic builds, where
`blorp_list_empty_acquire` is a function; in the normal build it is a macro with no
count operation, so the counted program is the normal build and ignores it. The
diagnostic build's `#define blorp_string_release blorp_string_release_counted`
renames a helper, so a helper's name may appear as the name of a `#define` that the
normal build does not keep.
"""
import os
import re
import subprocess
import sys

# `python3 -I` leaves this script's directory off the module path.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import c_literals  # noqa: E402

KINDS = ["record", "list", "union", "string", "other"]
CATEGORY_BITS = 7
CATEGORY_MASK = (1 << CATEGORY_BITS) - 1
# Characters before a parameter list searched for the function name; no name is longer.
NAME_WINDOW = 200

HELPER_CALL = re.compile(
    r"\b(blorp_(?:record|list|union|callable)_(?:dup|drop)_\w+|blorp_string_(?:retain|release))\s*\(")
LIST_RUNTIME_CALL = re.compile(r"\b(blorp_list_(?:get|append|concat|set|suffix|repeat)\w*)\s*\(")
STRING_RUNTIME_CALL = re.compile(r"\b(blorp_string_(?!retain\b|release\b)\w+)\s*\(")
LIST_RUNTIME_NAME = re.compile(r"blorp_list_(get|append|concat|set|suffix|repeat)_")
HELPER_NAME = re.compile(r"blorp_(?:record|list|union|callable)_(dup|drop)_\w+$|blorp_string_(retain|release)$")
RELEASE_NAME = re.compile(r"blorp_(record|list|union|callable)_release_\w+$")
USER_NAME = re.compile(r"blorp_f_(\d+)$")
# A use of one of the runtime's four count macros (see the docstring).
COUNT = re.compile(r"\bblorp_(?:size|record)_count_(add|subtract)\(")
DIRECTIVE = re.compile(r"^[ \t]*#(?:\\\n|[^\n])*", re.M)
DEFINED_NAME = re.compile(r"^[ \t]*#[ \t]*define[ \t]+(\w+)", re.M)
# A line of `cc -E -dM` output: the macro's name, and `(` when it is function-like.
PREPROCESSED_DEFINE = re.compile(r"^#define (\w+)(\()?", re.M)
MARKER = re.compile(r"/\*RC:([^*]*)\*/")
# Top-level tokens the brace scan must step over without counting their braces: literals,
# comments and directives. It runs on hidden text, where every string literal is a placeholder.
SCAN = re.compile(c_literals.LITERAL_SCAN.pattern + r'|^[ \t]*#(?:\\\n|[^\n])*|[{}]', re.S | re.M)


def fail(message):
    sys.exit("error: instrument_rc: " + message)


def functions(source):
    """Return (name, body_start, body_end) for every top-level function body."""
    found, depth, open_at = [], 0, None
    for token in SCAN.finditer(source):
        text = token.group()
        if text == "{":
            if depth == 0:
                open_at = token.start()
            depth += 1
        elif text == "}":
            depth -= 1
            if depth == 0:
                name = function_name_before(source, open_at)
                if name:
                    found.append((name, open_at + 1, token.start()))
        # strings, comments and directives do not change depth
    return found


def function_name_before(source, brace):
    """The function a top-level `{` opens, or None for a struct, union or initializer."""
    index = brace - 1
    while index >= 0 and source[index].isspace():
        index -= 1
    if index < 0 or source[index] != ")":
        return None
    depth = 0
    while index >= 0:
        if source[index] == ")":
            depth += 1
        elif source[index] == "(":
            depth -= 1
            if depth == 0:
                break
        index -= 1
    named = re.search(r"(\w+)\s*$", source[max(0, index - NAME_WINDOW):index])
    return named.group(1) if named else None


def kind_of(function):
    for kind in KINDS[:4]:
        if function.startswith("blorp_" + kind):
            return KINDS.index(kind)
    return KINDS.index("other")


def match_end(source, open_paren):
    depth = 0
    for index in range(open_paren, len(source)):
        if source[index] == "(":
            depth += 1
        elif source[index] == ")":
            depth -= 1
            if depth == 0:
                return index + 1
    fail("unbalanced parenthesis")


def count_operations(body, function, counter):
    """Wrap each count macro use so it also bumps `counter(kind, direction)`; return (text, sites)."""
    pieces, cursor, sites = [], 0, 0
    for match in COUNT.finditer(body):
        end = match_end(body, match.end() - 1)
        direction = 0 if match.group(1) == "add" else 1
        pieces.append(body[cursor:match.start()])
        pieces.append("(%s,%s)" % (counter(kind_of(function), direction), body[match.start():end]))
        cursor = end
        sites += 1
    pieces.append(body[cursor:])
    return "".join(pieces), sites


class Categories:
    def __init__(self):
        self.names = ["untagged"]

    def number(self, name):
        if name not in self.names:
            self.names.append(name)
            if len(self.names) > CATEGORY_MASK + 1:
                fail("more than %d categories" % (CATEGORY_MASK + 1))
        return self.names.index(name)


def region_tags(body, name):
    """Per-call categories inside a user function body: split at its marker regions."""
    acquired, created = {}, {}
    for marker in MARKER.finditer(body):
        fields = marker.group(1).split()
        if fields[:2] == ["B", "A"]:
            owner, origins, origin = fields[5], acquired, fields[2]
        elif fields[0] == "K":
            owner, origins, origin = fields[1], created, fields[2]
        else:
            continue
        # Ownership creates each owner once, so a second origin is a marker bug,
        # never something to settle by taking the last one.
        if owner in acquired or owner in created:
            fail("%s marks owner %s's origin twice" % (name, owner))
        origins[owner] = origin
    pieces, cursor, category = [], 0, "unmarked"
    for marker in MARKER.finditer(body):
        pieces.append((body[cursor:marker.start()], category))
        cursor = marker.end()
        fields = marker.group(1).split()
        if fields[0] == "B":
            if fields[1] == "A":
                reason, source, pair = fields[2:5]
                category = "acquire:" + reason + ("" if reason == "projection" else ":" + source)
                category += "+pair" if pair == "pair" else ""
            else:
                owner, partner = fields[2:4]
                origin = acquired.get(owner) or created.get(owner)
                if origin is None:
                    fail("%s drops owner %s, which no marker created" % (name, owner))
                category = "drop:" + origin + ("" if partner == "none" else "+pair:" + partner)
        elif fields[0] == "E":
            category = "unmarked"
    pieces.append((body[cursor:], category))
    return pieces


def tag_calls(text, tag_expression):
    return HELPER_CALL.sub(lambda m: "(blorp_rc_tag=%s,%s)(" % (tag_expression, m.group(1)), text)


def rewrite_tagged(name, body, categories, macros):
    user = USER_NAME.match(name)
    if user:
        number = int(user.group(1))
        function_bits = number << CATEGORY_BITS

        def tag_runtime_call(match):
            if match.group(1) in macros:
                return match.group(0)
            return "(blorp_rc_tag=%du,%s)(" % (function_bits, match.group(1))

        out = []
        for text, category in region_tags(body, name):
            text = tag_calls(text, "%du" % (function_bits | categories.number(category)))
            for pattern in (LIST_RUNTIME_CALL, STRING_RUNTIME_CALL):
                text = pattern.sub(tag_runtime_call, text)
            out.append(text)
        return "".join(out)
    list_runtime = LIST_RUNTIME_NAME.match(name)
    if list_runtime:
        category = categories.number("runtime_list:" + list_runtime.group(1))
        return tag_calls(body, "(blorp_rc_tag&~%du)|%du" % (CATEGORY_MASK, category))
    release = RELEASE_NAME.match(name)
    if release:
        # A release helper runs once the count is zero: every child drop is a cascade.
        category = categories.number("cascade:" + release.group(1))
        return tag_calls(body, "(blorp_rc_tag&~%du)|%du" % (CATEGORY_MASK, category))
    helper = HELPER_NAME.match(name)
    if helper:
        first_count = COUNT.search(body)
        if first_count is None:
            # No operation of its own: every child call runs under the caller's tag.
            if not HELPER_CALL.search(body):
                return body
            return "const unsigned blorp_rc_saved=blorp_rc_tag;" + tag_calls(body, "blorp_rc_saved")
        if name.split("_")[2] == "dup" or name.startswith("blorp_string_"):
            return body
        # After its own decrement a drop helper frees children: a cascade.
        parent = name.split("_")[1]
        category = categories.number("cascade:" + parent)
        head, tail = body[:first_count.start()], body[first_count.start():]
        return head + tag_calls(tail, "(blorp_rc_tag&~%du)|%du" % (CATEGORY_MASK, category))
    if HELPER_CALL.search(body):
        category = categories.number("runtime_other")
        return tag_calls(body, "(blorp_rc_tag&~%du)|%du" % (CATEGORY_MASK, category))
    return body


def normal_build_macros(path):
    """Every macro the normal build defines, and the function-like ones (see the docstring)."""
    result = subprocess.run(["cc", "-E", "-dM", "-w", path], capture_output=True, text=True)
    if result.returncode != 0:
        fail("cc -E -dM failed on %s: %s" % (path, result.stderr.strip()[-500:]))
    defines = PREPROCESSED_DEFINE.findall(result.stdout)
    return {name for name, _ in defines}, {name for name, paren in defines if paren}


def check_only_calls(source, macros):
    """Every mention of a helper must be a call or a declaration, or a tag could be missed.

    The one exception is the name of a `#define` that the normal build does not keep,
    today only the diagnostic build's `blorp_string_release` alias (see the docstring).
    """
    defined = {m.start(1) for m in DEFINED_NAME.finditer(source)}
    for match in re.finditer(r"\b(blorp_(?:record|list|union|callable)_(?:dup|drop)_\w+|blorp_string_(?:retain|release))\b(?!\s*\()", source):
        if match.start() not in defined or match.group(1) in macros:
            fail("helper %s is used other than by a call (offset %d)" % (match.group(1), match.start()))


PRELUDE_COMMON = """#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
"""


def rewrite(source, mode, macros):
    """`macros` are the normal build's function-like macros, which a tag cannot wrap:
    `(tag, name)(...)` needs a function."""
    categories = Categories()
    for helper in macros:
        if HELPER_NAME.match(helper):
            fail("helper %s is a function-like macro, which a tag cannot wrap" % helper)
    pieces, cursor, wrapped = [], 0, 0
    for name, start, end in functions(source):
        body = source[start:end]
        if mode == "tagged":
            body = rewrite_tagged(name, body, categories, macros)
            counter = lambda kind, direction: "blorp_rc_counts[blorp_rc_tag][%d]++" % (kind * 2 + direction)
        else:
            counter = lambda kind, direction: "blorp_rc_kind_counts[%d]++" % (kind * 2 + direction)
        body, sites = count_operations(body, name, counter)
        wrapped += sites
        pieces.append(source[cursor:start])
        pieces.append(body)
        cursor = end
    pieces.append(source[cursor:])
    found = count_uses(source)
    if wrapped != found:
        fail("wrapped %d count operations but the source has %d; one sits outside a function body" % (wrapped, found))
    return "".join(pieces), categories


def count_uses(source):
    """Count macro uses outside preprocessor lines, where the macros are defined."""
    return len(COUNT.findall(DIRECTIVE.sub("", source)))


def prelude(mode, function_limit):
    kinds = ",".join('"%s"' % kind for kind in KINDS)
    if mode == "kinds":
        return PRELUDE_COMMON + """static unsigned long blorp_rc_kind_counts[10];
static void blorp_rc_report(void){static const char *kinds[]={%s};const char *path=getenv("BLORP_RC_OUT");
FILE *out=path?fopen(path,"w"):stderr;if(!out)return;
for(int k=0;k<5;k++)for(int d=0;d<2;d++)fprintf(out,"%%s\\t%%s\\t%%lu\\n",kinds[k],d?"dec":"inc",blorp_rc_kind_counts[2*k+d]);
if(path)fclose(out);}
__attribute__((constructor)) static void blorp_rc_install(void){atexit(blorp_rc_report);}
""" % kinds
    tags = (function_limit + 1) << CATEGORY_BITS
    return PRELUDE_COMMON + """static unsigned long blorp_rc_counts[%d][10];
static unsigned blorp_rc_tag;
static void blorp_rc_report(void){static const char *kinds[]={%s};const char *path=getenv("BLORP_RC_OUT");
FILE *out=path?fopen(path,"w"):stderr;if(!out)return;
for(unsigned t=0;t<%du;t++)for(int k=0;k<5;k++)for(int d=0;d<2;d++){unsigned long n=blorp_rc_counts[t][2*k+d];
if(n)fprintf(out,"%%s\\t%%s\\t%%u\\t%%u\\t%%lu\\n",kinds[k],d?"dec":"inc",t>>%d,t&%du,n);}
if(path)fclose(out);}
__attribute__((constructor)) static void blorp_rc_install(void){atexit(blorp_rc_report);}
""" % (tags, kinds, tags, CATEGORY_BITS, CATEGORY_MASK)


def main():
    arguments = sys.argv[1:]
    if len(arguments) == 3 and arguments[0] == "--kinds":
        mode, source_path, output_path, categories_path = "kinds", arguments[1], arguments[2], None
    elif len(arguments) == 4 and arguments[0] == "--tagged":
        mode, source_path, output_path, categories_path = "tagged", arguments[1], arguments[2], arguments[3]
    else:
        sys.exit(__doc__)
    with open(source_path) as handle:
        source = handle.read()
    macros, function_macros = normal_build_macros(source_path)
    source, literals = c_literals.hide(source)
    check_only_calls(source, macros)
    rewritten, categories = rewrite(source, mode, function_macros)
    limit = max([int(m.group(1)) for m in re.finditer(r"\bblorp_f_(\d+)\(", source)] or [0])
    with open(output_path, "w") as handle:
        handle.write(prelude(mode, limit) + c_literals.restore(rewritten, literals))
    if categories_path:
        with open(categories_path, "w") as handle:
            handle.write("".join("%d\t%s\n" % (index, name) for index, name in enumerate(categories.names)))
    print("instrumented %s: %d count operations, %d categories"
          % (mode, count_uses(source), len(categories.names)), file=sys.stderr)


if __name__ == "__main__":
    main()
