"""Push a local commit to GitHub through the Git Data API.

This machine cannot reach github.com:443 - `git push` dies with "Connection was
reset" or a 21 s timeout - while api.github.com and codeload.github.com answer
normally. So pushing over the normal transport is not an option, but the REST
API is.

The commit is rebuilt server-side rather than uploaded: same base tree, same
blobs, same author/committer identity, same timestamps. What the script
guarantees is that the **tree** round-trips byte for byte - every blob is
verified by its content hash, and the assembled tree is compared against the
local one before the ref moves.

The commit SHA is a different matter and is deliberately not compared. GitHub
rewrites commit objects on the way in (it normalises the message and strips the
trailing newline), so the same content comes back with a different id. The
remote therefore diverges from the local history by SHA while agreeing on every
file. That is why the base is the remote ref rather than the local parent: the
parent commit we would otherwise name does not exist on the server, only its
twin does, and naming it fails with "Parent SHA does not exist".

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

    # The base must be a tree the server already has. Two candidates, and they
    # are not interchangeable:
    #
    #   - the local parent's tree, when the parent was pushed by this script and
    #     therefore exists on the server;
    #   - whatever the remote ref points at right now.
    #
    # They are normally the same tree, and when they are, either works. They
    # diverge whenever a commit reached GitHub by another route: the server
    # rewrites commit objects (it normalises the message and drops the trailing
    # newline), so the SHA it hands back is not the local one. Pushing the next
    # commit from the local parent then fails with "Parent SHA does not exist or
    # is not a commit object" - the parent we named is not on the server, only
    # its twin is.
    #
    # So: anchor on the remote ref, and treat the local parent's tree as a check
    # rather than as the base. If the two trees disagree, the branch has moved
    # underneath us and the diff below would be against the wrong base - that is
    # a real problem and worth stopping for.
    remote = call("GET", "/repos/%s/git/ref/heads/%s" % (slug, ref), token)
    remote_sha = remote["object"]["sha"]
    remote_commit = call("GET", "/repos/%s/git/commits/%s" % (slug, remote_sha), token)
    base_tree = remote_commit["tree"]["sha"]

    parent_tree = git("rev-parse", "%s^{tree}" % parent).strip()
    if parent_tree != base_tree:
        raise SystemExit(
            "remote %s is at %s (tree %s) but this commit's parent %s has tree %s.\n"
            "The branch moved since this commit was made - rebase it before pushing."
            % (ref, remote_sha[:12], base_tree[:12], parent[:12], parent_tree[:12])
        )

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
        "parents": [remote_sha],
        "author": {"name": author[0], "email": author[1], "date": author[2]},
        "committer": {"name": committer[0], "email": committer[1], "date": committer[2]},
    })

    # The SHA is not expected to match. The server rewrites commit objects - it
    # normalises the message and strips the trailing newline - so the same
    # content comes back with a different id. What must match is the tree: that
    # is the snapshot of the files, and it is the only thing a reader of the
    # branch sees. A mismatch there means the blobs did not survive the round
    # trip, and that is worth stopping for.
    if commit["tree"]["sha"] != tree["sha"]:
        raise SystemExit(
            "server stored tree %s but we sent %s; refusing to move the ref."
            % (commit["tree"]["sha"], tree["sha"])
        )
    print("commit %s (tree matches; local sha was %s)" % (commit["sha"][:12], sha[:12]))

    refs = call("PATCH", "/repos/%s/git/refs/heads/%s" % (slug, ref), token, {
        "sha": commit["sha"],
        "force": False,
    })
    print("ref %s -> %s" % (ref, refs["object"]["sha"][:12]))


main()
