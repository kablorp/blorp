"""Hide the string literals of generated C from the attribution instrumenters, then restore them.

The compiler writes a String constant's bytes as a C string literal, so its own C holds
helper names, calls and definitions as text: the runtime's source and the emitter's pieces
of C. instrument_copies.py and instrument_rc.py must scan and rewrite only code, and must
give every literal back unchanged, or the instrumented compiler would write different C
and the stage's identity check would fail. Comments stay visible, since the
reference-count markers are comments.
"""
import re
import sys

# A string literal, or what the literal scan must step over: a character literal or a
# comment, either of which can hold a quote that does not start a literal.
LITERAL_SCAN = re.compile(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|/\*.*?\*/|//[^\n]*', re.S)
HIDDEN_LITERAL = re.compile(r'"@(\d+)"')


def hide(source):
    """`source` with string literal N replaced by the placeholder `"@N"`, and the literals in order."""
    literals = []

    def placeholder(match):
        if not match.group().startswith('"'):
            return match.group()
        literals.append(match.group())
        return '"@%d"' % (len(literals) - 1)

    return LITERAL_SCAN.sub(placeholder, source), literals


def restore(text, literals):
    """`text` with each placeholder replaced by its literal; every literal must come back once."""
    restored, count = HIDDEN_LITERAL.subn(lambda match: literals[int(match.group(1))], text)
    if count != len(literals):
        sys.exit("error: c_literals: restored %d string literals of %d; a comment or a rewrite "
                 "changed the \"@N\" placeholders" % (count, len(literals)))
    return restored
