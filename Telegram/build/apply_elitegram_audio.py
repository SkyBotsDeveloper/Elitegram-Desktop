from pathlib import Path
from subprocess import run


root = Path(__file__).resolve().parents[2]
patches = Path(__file__).with_name("elitegram-audio")

for module, filename in (
    ("Telegram/ThirdParty/tgcalls", "tgcalls.diff"),
    ("Telegram/lib_webrtc", "lib_webrtc.diff"),
):
    directory = root / module
    patch = patches / filename
    git = ["git", "-C", str(directory)]
    if run([*git, "apply", "--reverse", "--check", "--whitespace=nowarn", str(patch)],
           capture_output=True).returncode == 0:
        continue
    run([*git, "apply", "--whitespace=nowarn", str(patch)], check=True)
