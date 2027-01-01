#!/bin/sh
# Installs the most recently released blorp command for this machine:
#
#   curl -fsSL https://raw.githubusercontent.com/kablorp/blorp/main/scripts/install.sh | sh
#
# It downloads one file, checks its SHA-256 against the release's SHA256SUMS,
# and puts it at $BLORP_INSTALL_DIR/blorp (default ~/.local/bin/blorp). It
# never uses sudo and never edits a shell configuration file. Where a blorp is
# already installed it asks on the terminal before it replaces it;
# BLORP_INSTALL_REPLACE=yes answers ahead of time, for a run with no terminal.
set -eu

repository=https://github.com/kablorp/blorp
# Where this script is served, for the help that shows the command again.
script_address=https://raw.githubusercontent.com/kablorp/blorp/main/scripts/install.sh

fail() {
    echo "install: error: $1" >&2
    echo "help: $2" >&2
    exit 1
}

# What a new install may still need, said after an install and when the
# latest release is already there.
advise() {
    case ":$PATH:" in
        *":$directory:"*) ;;
        *) echo "$directory is not on PATH. Add it: export PATH=\"$directory:\$PATH\"" ;;
    esac
    if ! command -v cc > /dev/null; then
        echo "blorp run and blorp test link with cc, which is not installed. Install Clang or GCC."
    fi
}

# What `blorp version` prints for $directory/blorp, or nothing when it cannot
# say. It is what tells a user that a blorp and a release are the same build.
installed_version() {
    if said=$("$directory/blorp" version 2> /dev/null); then
        printf '%s' "$said"
    fi
}

# Whether the user agrees to replace $directory/blorp, which is not release
# $tag. The script itself arrives on standard input (curl | sh), so the
# question goes to the terminal, and only yes replaces.
confirm_replacement() {
    [ -z "${BLORP_INSTALL_REPLACE-}" ] || return 0
    # The subshell keeps a terminal that cannot be opened from ending the script.
    (: < /dev/tty) 2> /dev/null ||
        fail "$directory/blorp is installed, and there is no terminal to ask whether to replace it" \
            "to replace it: curl -fsSL $script_address | BLORP_INSTALL_REPLACE=yes sh"
    printf '%s is installed. Replace it with %s? [y/N] ' "$directory/blorp" "$tag" > /dev/tty
    read -r answer < /dev/tty || answer=
    case $answer in
        y | Y | yes | Yes | YES) return 0 ;;
        *) return 1 ;;
    esac
}

# The whole script is one function, called on the last line, so that a
# download cut short runs nothing.
install_blorp() {
    directory=${BLORP_INSTALL_DIR:-${HOME:?set HOME or BLORP_INSTALL_DIR}/.local/bin}
    case ${BLORP_INSTALL_REPLACE-} in
        "" | yes) ;;
        *)
            fail "BLORP_INSTALL_REPLACE is $BLORP_INSTALL_REPLACE" \
                "set it to yes, or leave it unset to be asked"
            ;;
    esac

    case "$(uname -s) $(uname -m)" in
        "Darwin arm64") target=aarch64-apple-darwin ;;
        "Linux aarch64" | "Linux arm64") target=aarch64-unknown-linux-gnu ;;
        "Linux x86_64") target=x86_64-unknown-linux-gnu ;;
        *)
            fail "there is no released blorp for $(uname -s) $(uname -m)" \
                "build it from source: $repository#build-and-test-the-compiler"
            ;;
    esac

    if command -v sha256sum > /dev/null; then
        sha256="sha256sum"
    elif command -v shasum > /dev/null; then
        sha256="shasum -a 256"
    else
        fail "neither sha256sum nor shasum is installed" "install one and run this again"
    fi

    # GitHub redirects /releases/latest to the newest release's page, whose
    # address ends in its tag. Both downloads then name that tag, so the
    # binary and its checksum come from one release even when another is
    # published between them.
    latest=$(curl -fsSL -o /dev/null -w '%{url_effective}' "$repository/releases/latest") ||
        fail "could not reach $repository" "check the network connection and run this again"
    tag=${latest##*/}
    case $tag in
        blorp-seed-*) ;;
        *) fail "GitHub named no blorp release ($latest)" "report it: $repository/issues" ;;
    esac
    release=$repository/releases/download/$tag

    sums=$(curl -fsSL "$release/SHA256SUMS") ||
        fail "could not download SHA256SUMS from $tag" "run this again"
    expected=$(printf '%s\n' "$sums" | awk -v name="blorp-$target" '$2 == name { print $1 }')
    [ -n "$expected" ] ||
        fail "$tag lists no checksum for blorp-$target" "report it: $repository/issues"

    # mv would put the download inside a directory of that name.
    [ ! -d "$directory/blorp" ] ||
        fail "$directory/blorp is a directory" "set BLORP_INSTALL_DIR to another folder"
    # -L finds a link that points nowhere, which -e does not.
    if [ -e "$directory/blorp" ] || [ -L "$directory/blorp" ]; then
        # Only a file that can run is the release: a copy that lost its
        # permission is replaced, and anything that is no file is not read.
        if [ -f "$directory/blorp" ] && [ -x "$directory/blorp" ]; then
            installed=$($sha256 "$directory/blorp" | awk '{ print $1 }')
            if [ "$installed" = "$expected" ]; then
                version=$(installed_version)
                if [ -n "$version" ]; then
                    echo "$directory/blorp is already blorp $version (release $tag), the latest release."
                else
                    echo "$directory/blorp is already $tag, the latest release."
                fi
                advise
                return 0
            fi
        fi
        if ! confirm_replacement; then
            echo "Kept $directory/blorp."
            return 0
        fi
    fi
    mkdir -p "$directory"
    # The download has its own name, so two installs at once cannot swap
    # files, and it is removed however the script ends unless it was installed.
    download=$(mktemp "$directory/blorp.download.XXXXXX")
    trap 'rm -f "$download"' EXIT
    trap 'exit 130' HUP INT TERM
    curl -fsSL -o "$download" "$release/blorp-$target" ||
        fail "could not download blorp-$target from $tag" "run this again"

    actual=$($sha256 "$download" | awk '{ print $1 }')
    [ "$actual" = "$expected" ] ||
        fail "the download's SHA-256 is $actual, and $tag lists $expected" "run this again"

    # A binary that cannot start here says why, as a missing libc version does.
    chmod 755 "$download"
    if ! complaint=$("$download" help 2>&1); then
        printf '%s\n' "$complaint" >&2
        fail "the released blorp does not start on this machine" \
            "$repository#install says what a release needs; report anything else at $repository/issues"
    fi
    mv -f "$download" "$directory/blorp"

    # A release that cannot say its version is named by its tag.
    version=$(installed_version)
    if [ -n "$version" ]; then
        echo "Installed blorp $version (release $tag) as $directory/blorp."
    else
        echo "Installed $tag as $directory/blorp."
    fi
    advise
}

install_blorp
