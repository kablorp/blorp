"""What signatures.py and chains.py share: a run of the program that blorp/test/test_compile/
fixtures/certificates/certificates.brp makes, which names the lines that it answers otherwise
than they say."""
import pathlib, subprocess, sys, tempfile


def differing(program, kind, lines, count):
    """The notes that PROGRAM gives back for LINES, of which COUNT ask for an answer."""
    with tempfile.TemporaryDirectory() as folder:
        file = pathlib.Path(folder) / "lines.txt"
        file.write_text("\n".join(lines) + "\n")
        run = subprocess.run([program, kind, file], capture_output=True, text=True, timeout=1800)
    start, end = f"{count} {kind}; wrong: [", "]\n"
    if run.returncode or run.stderr or not (run.stdout.startswith(start) and run.stdout.endswith(end)):
        sys.exit(f"exit {run.returncode}; {run.stdout[:200]}; {run.stderr[-600:]}")
    return [note for note in run.stdout[len(start):-len(end)].split(", ") if note]
