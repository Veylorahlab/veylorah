#!/usr/bin/env bash

readonly GUIX_ATTESTATION_FORMAT="veylorah-guix-attestation-v1"
readonly GUIX_ATTESTATION_REPOSITORY="https://github.com/Veylorahlab/veylorah"
readonly GUIX_ATTESTATION_RECIPE="contrib/guix/manifest.scm"

guix_file_sha256() {
    sha256sum -- "$1" | awk '{print $1}'
}

guix_full_commit() {
    git rev-parse --verify 'HEAD^{commit}'
}

# Usage: guix_validate_manifest_targets manifest version target...
guix_validate_manifest_targets() {
    local manifest="$1"
    local version="$2"
    shift 2
    local targets=( "$@" )
    local target previous_target expected_name line artifact_name
    local -A expected_artifacts=()
    local -A seen_artifacts=()

    if [[ ! "$version" =~ ^[A-Za-z0-9][A-Za-z0-9._+-]*$ ]]; then
        echo "ERR: Attestation version contains unsupported characters: '${version}'" >&2
        return 1
    fi
    if (( ${#targets[@]} == 0 )); then
        echo "ERR: Attestation does not name any build targets" >&2
        return 1
    fi

    expected_artifacts["veylorah-source-${version}.tar.gz"]=1
    previous_target=""
    for target in "${targets[@]}"; do
        if [[ ! "$target" =~ ^[A-Za-z0-9][A-Za-z0-9._+-]*$ ]]; then
            echo "ERR: Attestation target contains unsupported characters: '${target}'" >&2
            return 1
        fi
        if [[ -n "$previous_target" && "$target" < "$previous_target" ]]; then
            echo "ERR: Attestation targets are not in canonical order" >&2
            return 1
        fi
        if [[ -n "$previous_target" && "$target" == "$previous_target" ]]; then
            echo "ERR: Attestation target is duplicated: '${target}'" >&2
            return 1
        fi

        if [[ "$target" == *mingw* ]]; then
            expected_name="veylorah-${target}-${version}.zip"
        else
            expected_name="veylorah-${target}-${version}.tar.bz2"
        fi
        expected_artifacts["$expected_name"]=1
        previous_target="$target"
    done

    while IFS= read -r line || [[ -n "$line" ]]; do
        if [[ ! "$line" =~ ^[0-9a-f]{64}\ \ ([A-Za-z0-9][A-Za-z0-9._+-]*)$ ]]; then
            echo "ERR: Invalid artifact entry in '${manifest}': '${line}'" >&2
            return 1
        fi
        artifact_name="${BASH_REMATCH[1]}"
        if [[ -z "${expected_artifacts[$artifact_name]+present}" ]]; then
            echo "ERR: Artifact is not bound to an attested target: '${artifact_name}'" >&2
            return 1
        fi
        if [[ -n "${seen_artifacts[$artifact_name]+present}" ]]; then
            echo "ERR: Artifact is listed more than once: '${artifact_name}'" >&2
            return 1
        fi
        seen_artifacts["$artifact_name"]=1
    done < "$manifest"

    for expected_name in "${!expected_artifacts[@]}"; do
        if [[ -z "${seen_artifacts[$expected_name]+present}" ]]; then
            echo "ERR: Attested artifact is missing: '${expected_name}'" >&2
            return 1
        fi
    done
}

# Usage: guix_write_attestation manifest version target...
guix_write_attestation() {
    local manifest="$1"
    local version="$2"
    shift 2
    local targets=( "$@" )
    local target_list
    local IFS=' '

    if ! guix_validate_manifest_targets "$manifest" "$version" "${targets[@]}"; then
        return 1
    fi
    target_list="${targets[*]}"

    printf '%s\n' \
        "format=${GUIX_ATTESTATION_FORMAT}" \
        "repository=${GUIX_ATTESTATION_REPOSITORY}" \
        "commit=$(guix_full_commit)" \
        "version=${version}" \
        "recipe=${GUIX_ATTESTATION_RECIPE}" \
        "recipe-sha256=$(guix_file_sha256 "$GUIX_ATTESTATION_RECIPE")" \
        "targets=${target_list}" \
        "artifact-manifest=all.SHA256SUMS" \
        "artifact-manifest-sha256=$(guix_file_sha256 "$manifest")"
}

# Usage: guix_validate_attestation attestation manifest version
guix_validate_attestation() {
    local attestation="$1"
    local manifest="$2"
    local version="$3"
    local lines=()
    local targets=()

    mapfile -t lines < "$attestation"
    if (( ${#lines[@]} != 9 )); then
        echo "ERR: Attestation must contain exactly nine context fields: '${attestation}'" >&2
        return 1
    fi

    [[ "${lines[0]}" == "format=${GUIX_ATTESTATION_FORMAT}" ]] || {
        echo "ERR: Unsupported attestation format in '${attestation}'" >&2
        return 1
    }
    [[ "${lines[1]}" == "repository=${GUIX_ATTESTATION_REPOSITORY}" ]] || {
        echo "ERR: Attestation has the wrong repository identity: '${attestation}'" >&2
        return 1
    }
    [[ "${lines[2]}" == "commit=$(guix_full_commit)" ]] || {
        echo "ERR: Attestation does not name the current full commit: '${attestation}'" >&2
        return 1
    }
    [[ "${lines[3]}" == "version=${version}" ]] || {
        echo "ERR: Attestation does not name the requested version: '${attestation}'" >&2
        return 1
    }
    [[ "${lines[4]}" == "recipe=${GUIX_ATTESTATION_RECIPE}" ]] || {
        echo "ERR: Attestation has the wrong Guix recipe path: '${attestation}'" >&2
        return 1
    }
    [[ "${lines[5]}" == "recipe-sha256=$(guix_file_sha256 "$GUIX_ATTESTATION_RECIPE")" ]] || {
        echo "ERR: Attestation does not match the current Guix recipe: '${attestation}'" >&2
        return 1
    }
    [[ "${lines[6]}" == targets=* ]] || {
        echo "ERR: Attestation does not name its build targets: '${attestation}'" >&2
        return 1
    }
    [[ "${lines[7]}" == "artifact-manifest=all.SHA256SUMS" ]] || {
        echo "ERR: Attestation has the wrong artifact manifest name: '${attestation}'" >&2
        return 1
    }
    [[ "${lines[8]}" == "artifact-manifest-sha256=$(guix_file_sha256 "$manifest")" ]] || {
        echo "ERR: Attestation does not match its artifact manifest: '${attestation}'" >&2
        return 1
    }

    read -r -a targets <<< "${lines[6]#targets=}"
    guix_validate_manifest_targets "$manifest" "$version" "${targets[@]}"
}
