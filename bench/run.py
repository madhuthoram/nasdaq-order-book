"""Repeats the speed measurements and saves every single one.

usage: python3 bench/run.py FILE OUT.csv ROUNDS COMMAND [COMMAND ...]
A COMMAND is what comes after build/bench, without the file, for example "parse" or "book fast".
Every round runs each command once, and every second round runs them in reverse, so that a slow drift of the
machine (heat, other programs) does not always hit the same one.
"""
import csv, pathlib, statistics, subprocess, sys

file, out, rounds, commands = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4:]
bench = pathlib.Path(__file__).resolve().parent.parent / "build" / "bench"
rows, states = [], set()
for round_number in range(1, rounds + 1):
    for command in commands if round_number % 2 else reversed(commands):
        run = subprocess.run([bench, *command.split(), file], capture_output=True, text=True)
        if run.returncode:
            sys.exit(f"{command}: {run.stderr}")
        for line in run.stdout.splitlines():
            name, value = line.split()
            if name == "state":
                if command.startswith("book"):
                    states.add(value)
            else:
                rows.append((command, round_number, name, value))
        with open(out, "w", newline="") as f:  # after every run, so that a stopped job loses nothing
            csv.writer(f).writerows([("command", "round", "name", "value"), *rows])

if len(states) > 1:
    sys.exit(f"the variants ended with different books: {states}")
print(f"{'command':28} {'name':30} {'median':>12} {'lowest':>12} {'highest':>12}")
for command in commands:
    for name in dict.fromkeys(r[2] for r in rows if r[0] == command):
        values = [float(r[3]) for r in rows if r[0] == command and r[2] == name]
        print(f"{command:28} {name:30} {statistics.median(values):12.6g} {min(values):12.6g} {max(values):12.6g}")
if states:
    print("all books ended the day in the same state:", *states)
