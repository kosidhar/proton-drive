# The release-signing key (#523). sign-release.sh signs with it; check-signatures.sh and verify-release.sh check
# releases against it. The fingerprint is pinned here, apart from the public key file next to this one, so a key file
# that was swapped for another key is caught rather than trusted.
# shellcheck disable=SC2034  # sourced: the scripts that source it use these
RELEASE_KEY_FINGERPRINT=59BA0BB7EB1BD6632452ED71610BDB6148EE6FA2
RELEASE_KEY_FILE=kosidhar-protondrive-release-key.asc
