"""signatures.py PROGRAM VECTORS -- gives PROGRAM every signature of Wycheproof's files in the
folder VECTORS that is for a scheme of the library, and judges its answers. Run with python3
-I, since the vectors are downloaded."""
import collections, json, pathlib, sys

sys.path.insert(0, str(pathlib.Path(__file__).parent))
from judge import differing

program, vectors = sys.argv[1], pathlib.Path(sys.argv[2])
FILES = [
    *(f"ecdsa_secp{curve}_test" for curve in ("256r1_sha256", "256r1_sha512", "384r1_sha256", "384r1_sha384", "384r1_sha512")),
    *(f"rsa_signature_{size}_sha{name}_test" for size in (2048, 3072, 4096, 8192) for name in (256, 384, 512)),
    *(f"rsa_pss_{form}_test" for form in ("2048_sha256_mgf1_32", "2048_sha384_mgf1_48", "3072_sha256_mgf1_32",
        "4096_sha256_mgf1_32", "4096_sha384_mgf1_48", "4096_sha512_mgf1_32", "4096_sha512_mgf1_64", "misc", "misc_params")),
]
HASH_BYTES = {"SHA-256": 32, "SHA-384": 48, "SHA-512": 64}
# The AlgorithmIdentifier of each scheme, as certificates have it.
ECDSA = {"SHA-256": "300a06082a8648ce3d040302", "SHA-384": "300a06082a8648ce3d040303", "SHA-512": "300a06082a8648ce3d040304"}
PKCS1 = {"SHA-256": "300d06092a864886f70d01010b0500", "SHA-384": "300d06092a864886f70d01010c0500",
    "SHA-512": "300d06092a864886f70d01010d0500"}
HASH_NUMBERS = {"SHA-256": 1, "SHA-384": 2, "SHA-512": 3}
PSS = {name: "304106092a864886f70d01010a3034a00f300d060960864801650304020{0}0500a11c301a06092a864886f70d010108300d0609608648016503040"
    "20{0}0500a2030201{1:02x}".format(HASH_NUMBERS[name], size) for name, size in HASH_BYTES.items()}
ALGORITHMS = {"EcdsaVerify": ECDSA, "RsassaPkcs1Verify": PKCS1, "RsassaPssVerify": PSS, "RsassaPssWithParametersVerify": PSS}
# rsaEncryption, which a web server's key has whatever its signatures (Baseline
# Requirements, section 7.1.3.1.1). Some of the vectors' keys are for PSS alone.
RSA_KEY = "300d06092a864886f70d0101010500"


def is_ours(group):
    """Whether the group's parameters are ones that the scheme of its hash has."""
    if ALGORITHMS[group["type"]] is not PSS:
        return True
    return (group["mgfSha"] == group["sha"] and int(group["sLen"]) == HASH_BYTES[group["sha"]]
        and RSA_KEY in group["publicKeyDer"][:60])


lines, results, skipped, others = [], collections.Counter(), 0, 0
for file in FILES:
    suite = json.loads((vectors / f"{file}.json").read_text())
    assert suite["numberOfTests"] == sum(len(group["tests"]) for group in suite["testGroups"]), file
    for group in suite["testGroups"]:
        if group["sha"] not in HASH_BYTES:
            skipped += len(group["tests"])
            continue
        for test in group["tests"]:
            result = test["result"] if is_ours(group) else "other parameters"
            results[result] += 1
            # Either answer to an acceptable one will do: its note says which it was.
            answer = "accepted" if result == "valid" else "refused"
            for field in (group["publicKeyDer"], test["msg"], test["sig"]):
                bytes.fromhex(field)
            lines.append(" ".join([answer, group["publicKeyDer"], ALGORITHMS[group["type"]][group["sha"]], test["msg"] or "-",
                test["sig"] or "-", f"{file}:{test['tcId']}:{result.replace(' ', '_')}"]))

wrong = differing(program, "signatures", lines, len(lines))
taken = [note for note in wrong if note.endswith(":acceptable")]
wrong = [note for note in wrong if note not in taken]
print(f"passed {len(lines) - len(wrong)} of {len(lines)}: {dict(results)}; of the acceptable, {len(taken)} accepted; "
    f"not applicable: {skipped} with another hash")
for note in wrong[:20]:
    print("wrong:", note)
sys.exit(bool(wrong))
