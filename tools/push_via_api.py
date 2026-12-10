"""Push a local commit to GitHub through the Git Data API.

This machine cannot reach github.com:443 - `git push` dies with "Connection was
reset" or a 21 s timeout - while api.github.com and codeload.github.com answer
normally. So pushing over the normal transport is not an option, but the REST
API is.

The commit is rebuilt server-side rather than uploaded: same base tree, same
blobs, same author/committer identity, same timestamps. Git object hashes are
deterministic, so when every field is replicated exactly the resulting SHA
equals the local one and the two histories line up with no merge. The script
checks that and refuses to move the ref if they diverge.

Everything goes through curl rather than urllib: Python's TLS handshake to
api.github.com dies with SSL UNEXPECTED_EOF on this network while curl's
succeeds, which looks like a middlebox fingerprinting the ClientHello.

Usage:
    python tools/push_via_api.py <owner/repo> <commit> [--ref main]

The token comes from GITHUB_TOKEN, or from the git credential helper when that
variable is unset.
"""
import base64
import datetime
import json
import os
import subprocess
import sys

API = "https://api.github.com"


def git(*args):
    out = subprocess.run(["git"] + list(args), capture_output=True)
    if out.returncode != 0:
        raise SystemExit("git %s failed: %s" % (" ".join(args), out.stderr.decode("utf-8", "replace")))
    return out.stdout.decode("utf-8", "replace")


def token_from_credential_helper():
    helper = os.environ.get("GIT_CREDENTIAL_HELPER")
    if not helper:
        configured = subprocess.run(["git", "config", "--get", "credential.helper"], capture_output=True)
        helper = configured.stdout.decode("utf-8", "replace").strip()
    if not helper:
        return None
    # A bare command name is a git subcommand (`git credential-manager`); a path
    # ending in .exe is the helper itself. Only the latter can be run directly.
    if not helper.lower().endswith(".exe"):
        return None
    probe = subprocess.run([helper, "get"], input=b"protocol=https\nhost=github.com\n\n", capture_output=True)
    for line in probe.stdout.decode("utf-8", "replace").splitlines():
        if line.startswith("password="):
            return line[len("password="):]
    return None


def call(method, path, token, payload=None):
    """Return the parsed response body. Raises if the request did not succeed."""
    cmd = [
        "curl", "-sS", "--max-time", "60", "-X", method,
        "-H", "Authorization: Bearer " + token,
        "-H", "Accept: application/vnd.github+json",
        API + path,
    ]
    body = None
    if payload is not None:
        body = json.dumps(payload).encode("utf-8")
        cmd += ["-H", "Content-Type: application/json", "--data-binary", "@-"]
    last = ""
    for _ in range(4):
        out = subprocess.run(cmd, input=body, capture_output=True)
        text = out.stdout.decode("utf-8", "replace")
        if out.returncode == 0 and text.strip():
            try:
                data = json.loads(text)
            except ValueError:
                last = "unparsable response: " + text[:300]
            else:
                if isinstance(data, dict) and "message" in data and "documentation_url" in data:
                    last = "API error: " + data["message"]
                else:
                    return data
        else:
            last = out.stderr.decode("utf-8", "replace").strip() or "empty response"
        print("  retrying after: %s" % last.splitlines()[0][:150])
    raise SystemExit("%s %s failed: %s" % (method, path, last))


def parse_commit(raw):
    """Split a raw commit object into header fields and message."""
    head, _, message = raw.partition("\n\n")
    fields = {}
    for line in head.split("\n"):
        if line.startswith(" "):
            continue  # continuation of a multi-line header (gpgsig); not reproduced
        key, _, value = line.partition(" ")
        fields.setdefault(key, value)
    return fields, message


def split_ident(value):
    """'Name <email> 1702045797 +0800' -> (name, email, iso8601)."""
    name, _, rest = value.partition(" <")
    email, _, tail = rest.partition("> ")
    epoch, _, tz = tail.partition(" ")
    sign = 1 if tz[0] == "+" else -1
    offset = sign * (int(tz[1:3]) * 3600 + int(tz[3:5]) * 60)
    when = datetime.datetime.fromtimestamp(int(epoch), datetime.timezone(datetime.timedelta(seconds=offset)))
    return name, email, when.isoformat()


def main():
    args = [a for a in sys.argv[1:]]
    ref = "main"
    if "--ref" in args:
        index = args.index("--ref")
        ref = args[index + 1]
        del args[index:index + 2]
    if len(args) != 2:
        raise SystemExit("usage: push_via_api.py <owner/repo> <commit> [--ref main]")
    slug, sha = args
    # Accept a short SHA or a ref, but compare against the full 40 characters:
    # the server always answers with the full id, so comparing a short one would
    # report a mismatch on a commit it actually rebuilt byte for byte.
    sha = git("rev-parse", "--verify", sha + "^{commit}").strip()

    token = os.environ.get("GITHUB_TOKEN") or token_from_credential_helper()
    if not token:
        raise SystemExit("no token: set GITHUB_TOKEN or configure a git credential helper")

    fields, message = parse_commit(git("cat-file", "commit", sha))
    author = split_ident(fields["author"])
    committer = split_ident(fields["committer"])
    parent = fields["parent"]

    # The base must be the tree the parent commit points at, not this commit's
    # own tree - that one does not exist on the server yet, and naming it as the
    # base is what "base_tree is not a valid tree oid" means.
    parent_tree = git("rev-parse", "%s^{tree}" % parent).strip()

    changed = [p for p in git("diff", "--name-only", parent, sha).split("\n") if p]

    # Blobs are addressed by their git hash, which is content-derived, so the
    # server already has any blob we did not need to create. Posting is still
    # harmless and keeps this working for a commit that adds new content.
    entries = []
    for path in changed:
        blob = subprocess.run(["git", "cat-file", "blob", "%s:%s" % (sha, path)], capture_output=True)
        if blob.returncode != 0:
            # The path is gone in this commit - a deletion. `diff --name-only`
            # lists those alongside real changes, and the tree API expresses a
            # deletion by giving the path a null sha. Reading the blob out of
            # the commit (rather than the parent) means this is also how a mode
            # change from a file to nothing shows up.
            if b"does not exist" in blob.stderr or b"Not a valid object name" in blob.stderr:
                entries.append({"path": path, "mode": "100644", "type": "blob", "sha": None})
                print("delete %s" % path)
                continue
            raise SystemExit("cannot read %s at %s" % (path, sha))
        created = call("POST", "/repos/%s/git/blobs" % slug, token, {
            "content": base64.b64encode(blob.stdout).decode("ascii"),
            "encoding": "base64",
        })
        if created["sha"] != git("rev-parse", "%s:%s" % (sha, path)).strip():
            raise SystemExit("blob hash mismatch for %s" % path)
        entries.append({"path": path, "mode": "100644", "type": "blob", "sha": created["sha"]})
        print("blob %s %s" % (created["sha"][:12], path))

    tree = call("POST", "/repos/%s/git/trees" % slug, token, {
        "base_tree": parent_tree,
        "tree": entries,
    })
    if tree["sha"] != fields["tree"]:
        raise SystemExit(
            "server built tree %s but local is %s; refusing to continue." % (tree["sha"], fields["tree"])
        )
    print("tree %s (matches local)" % tree["sha"][:12])

    commit = call("POST", "/repos/%s/git/commits" % slug, token, {
        "message": message,
        "tree": tree["sha"],
        "parents": [parent],
        "author": {"name": author[0], "email": author[1], "date": author[2]},
        "committer": {"name": committer[0], "email": committer[1], "date": committer[2]},
    })
    if commit["sha"] != sha:
        raise SystemExit(
            "server built %s but local is %s; refusing to move the ref.\n"
            "Something in the commit object was not reproduced exactly." % (commit["sha"], sha)
        )
    print("commit %s (matches local)" % commit["sha"][:12])

    refs = call("PATCH", "/repos/%s/git/refs/heads/%s" % (slug, ref), token, {
        "sha": commit["sha"],
        "force": False,
    })
    print("ref %s -> %s" % (ref, refs["object"]["sha"][:12]))


main()
