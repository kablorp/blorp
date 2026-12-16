"""numbers.py -- prints NUMBERS_DIGEST of the certificates suite's signature_cases.brp: the
SHA-512 of what Python's integers answer to the questions that the library is asked there."""
import hashlib


def made_bytes(label, count):
    blocks = (hashlib.sha512(f"{label} {block}".encode()).digest() for block in range(count // 64 + 1))
    return b"".join(blocks)[:count]


def modulus(shape, count):
    made = made_bytes(f"modulus {shape} {count}", count)
    shapes = (bytes([made[0] | 128]) + made[1:], b"\xff" * count, b"\3" + made[1:], b"\x80" + bytes(count - 1))
    values = bytearray(shapes[shape])
    values[-1] |= 1
    return int.from_bytes(values, "big")


def limbs(number):
    return (number.bit_length() + 29) // 30


answers = hashlib.sha512()
for count in range(1, 67):
    for shape in range(4):
        n = modulus(shape, count)
        left, right = (int.from_bytes(made_bytes(f"{side} {shape} {count}", count), "big") for side in ("left", "right"))
        if max(limbs(left), limbs(right)) > limbs(n):
            # The library takes no number of more limbs than the modulus has.
            continue
        left, right = left % n, right % n
        for a, b in ((left, right), (left, n - 1), (n - 1, n - 1), (0, right), (1, left)):
            for answer in (a * b % n, (a + b) % n, (a - b) % n, pow(a, 65537, n)):
                answers.update(answer.to_bytes(count, "big"))
print(answers.hexdigest())
