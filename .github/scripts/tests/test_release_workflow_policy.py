import pathlib
import re
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]
CANDIDATE = (ROOT / ".github/workflows/release.yml").read_text()
PUBLIC = (ROOT / ".github/workflows/public-release.yml").read_text()
SIGN = (ROOT / ".github/workflows/sign-windows-release.yml").read_text()
PREPARE = (ROOT / ".github/workflows/prepare-release-dependencies.yml").read_text()


def step(workflow: str, name: str) -> str:
    start = workflow.index(f"      - name: {name}\n")
    following = re.search(r"\n      - ", workflow[start + 1:])
    return workflow[start:start + 1 + following.start()] if following else workflow[start:]


def job(workflow: str, name: str) -> str:
    start = workflow.index(f"\n  {name}:\n") + 1
    following = re.search(r"\n  [A-Za-z0-9_-]+:\n", workflow[start:])
    return workflow[start:start + following.start() + 1] if following else workflow[start:]


class ReleaseWorkflowPolicyTests(unittest.TestCase):
    def test_the_tag_helper_passes_version_and_commit_and_qualification_reports_the_verified_tag(self):
        helper = (ROOT / ".github/workflows/release-tag-helper.yml").read_text()
        candidate = job(helper, "candidate")
        self.assertIn("needs: prepare", candidate)
        self.assertIn("uses: ./.github/workflows/release.yml", candidate)
        self.assertIn("version: ${{ inputs.version }}", candidate)
        self.assertIn("expected_sha: ${{ inputs.expected_sha }}", candidate)

        prepare = job(CANDIDATE, "prepare")
        self.assertNotIn("ref:", prepare)
        self.assertIn("candidate_tag: ${{ steps.tag.outputs.candidate_tag }}", prepare)
        tag = "${{ needs.prepare.outputs.candidate_tag }}"
        self.assertIn(f'--tag "{tag}"', step(CANDIDATE, "Verify candidate packaging reports"))
        self.assertIn(f"CANDIDATE_TAG: {tag}", step(CANDIDATE, "Record candidate provenance"))

    def test_rehearsals_are_manual_private_and_separate_from_promotion(self):
        rehearsal = (ROOT / ".github/workflows/rehearse-release.yml").read_text()
        triggers = rehearsal.split("\non:\n", 1)[1].split("\npermissions:", 1)[0]
        self.assertEqual(re.findall(r"^  (\w+):", triggers, re.M), ["workflow_dispatch"])
        self.assertIn("github.repository == 'WSJTX/wsjtx-internal'", job(rehearsal, "rehearse"))
        self.assertIn("uses: ./.github/workflows/release.yml", rehearsal)
        self.assertIn("version: ${{ inputs.version }}", rehearsal)
        self.assertIn("expected_sha: ${{ inputs.expected_sha }}", rehearsal)
        self.assertIn("rehearsal: true", rehearsal)
        self.assertNotIn(": write", rehearsal)
        self.assertNotIn("secrets:", rehearsal)
        self.assertNotIn("environment:", rehearsal)

        promotion = (ROOT / ".github/workflows/promote-release.yml").read_text()
        self.assertIn('!= ".github/workflows/release-tag-helper.yml"', job(promotion, "validate"))
        continuation = (ROOT / ".github/workflows/beta-continue.yml").read_text()
        name = re.search(r"^name: (.+)$", rehearsal, re.M).group(1)
        self.assertNotIn(name, continuation)

    def test_rehearsals_skip_only_the_tag_and_promotion_bundle(self):
        self.assertIn("default: false", CANDIDATE.split("      rehearsal:", 1)[1].split("permissions:", 1)[0])
        self.assertIn("inputs.rehearsal", CANDIDATE.split("concurrency:", 1)[1].split("jobs:", 1)[0])
        source = step(CANDIDATE, "Verify release source")
        self.assertIn("REHEARSAL: ${{ inputs.rehearsal }}", source)
        self.assertIn('if [ "$REHEARSAL" = true ] && [ "$GITHUB_REF" != "refs/heads/$BRANCH" ]', source)
        for name in ("Verify immutable candidate tag", "Record candidate provenance", "Upload complete candidate"):
            self.assertIn("if: ${{ !inputs.rehearsal }}", step(CANDIDATE, name))
        for name in ("Verify release source", "Validate prepared Linux images",
                     "Verify all candidate artifacts", "Verify candidate packaging reports"):
            self.assertNotIn("        if:", step(CANDIDATE, name))

    def test_both_macos_jobs_are_required_before_candidate_and_public_assembly(self):
        for workflow, gate in ((CANDIDATE, "candidate-ready"), (PUBLIC, "assemble")):
            self.assertIn("needs: [prepare, macos, macos-intel, linux, linux-arm, linux-armhf, windows]", job(workflow, gate))
            for name, arch, runner, target in (
                ("macos", "arm64", "macos-15", "14.4"),
                ("macos-intel", "x86_64", "macos-15-intel", "14.4"),
            ):
                body = job(workflow, name)
                needs = "needs: [prepare, macos-intel-deps]" if (gate, name) == ("assemble", "macos-intel") else "needs: prepare\n"
                self.assertIn(needs, body)
                self.assertNotIn("    if:", body)
                self.assertIn("uses: ./.github/workflows/build-macos.yml", body)
                self.assertIn(f"arch: {arch}", body)
                self.assertIn(f"runner: {runner}", body)
                self.assertIn(f'deployment_target: "{target}"', body)
                self.assertIn('qt_major: "6"', body)
                self.assertNotIn("rc_number:", body)
                self.assertNotIn("release_channel:", body)
                signing = "validation" if gate == "candidate-ready" else "${{ needs.prepare.outputs.macos_sign_mode }}"
                self.assertIn(f"signing_mode: {signing}", body)

    def test_public_intel_dependencies_build_in_their_own_job_with_the_build_tuple(self):
        deps = job(PUBLIC, "macos-intel-deps")
        build = job(PUBLIC, "macos-intel")
        self.assertIn("needs: prepare\n", deps)
        self.assertNotIn("    if:", deps)
        self.assertIn("runs-on: macos-15-intel", deps)
        self.assertIn("uses: ./.github/actions/warm-macos-deps", deps)
        for key in ("arch", "runner", "deployment_target", "qt_major", "hamlib_branch"):
            value = re.search(rf"\n      {key}: (.+)\n", build).group(1)
            self.assertIn(f"\n          {key}: {value}\n", deps)

    def test_intel_ci_is_opt_in_and_selected_artifacts_include_it(self):
        ci = (ROOT / ".github/workflows/ci.yml").read_text()
        intel = job(ci, "macos-intel")
        self.assertIn("needs: [prepare, linux]", intel)
        predicate = intel.split("    if: ", 1)[1].split("    uses:", 1)[0]
        self.assertEqual(predicate.strip(), "needs.prepare.outputs.full_ci == 'true'")
        self.assertIn("full_ci: ${{ steps.scope.outputs.full_ci }}\n", job(ci, "prepare"))
        selected = (ROOT / ".github/workflows/build-selected-artifacts.yml").read_text()
        self.assertIn("          - macos-x64\n", selected)
        body = job(selected, "macos-x64")
        self.assertIn("(inputs.targets == 'macos-x64' || inputs.targets == 'macos-and-windows' || inputs.targets == 'all')", body)
        self.assertIn("needs: [prepare, linux-smoke-x64]", body)
        for body in (intel, body):
            self.assertIn('arch: "x86_64"', body)
            self.assertIn('runner: "macos-15-intel"', body)
            self.assertIn('deployment_target: "14.4"', body)
            self.assertIn('qt_major: "6"', body)
            self.assertNotIn("release_channel:", body)
            self.assertNotIn("rc_number:", body)

    def test_macos_dispatch_defaults_and_compiler_selection_support_intel(self):
        build = (ROOT / ".github/workflows/build-macos.yml").read_text()
        runner = "${{ inputs.runner || (inputs.arch == 'x86_64' && 'macos-15-intel' || 'macos-15') }}"
        self.assertIn("runs-on: " + runner, job(build, "build"))
        self.assertIn("RUNNER: " + runner, job(build, "build"))
        self.assertIn("runs-on: " + runner, job(build, "sign_distribution"))
        self.assertIn("DEPLOYMENT_TARGET: ${{ inputs.deployment_target || (inputs.qt_major == '6' && '14.4' || (inputs.arch == 'x86_64' && '10.13' || '11.0')) }}", build)
        self.assertIn("          - x86_64\n", build)
        action = (ROOT / ".github/actions/warm-macos-deps/action.yml").read_text()
        self.assertIn("5:arm64:macos-15:11.0|5:x86_64:macos-15-intel:10.13|"
                      "6:arm64:macos-15:14.4|6:x86_64:macos-15-intel:14.4)", build)
        self.assertIn("6:arm64:macos-15:14.4|6:x86_64:macos-15-intel:14.4)", action)
        for text in (build, action):
            self.assertIn("if: inputs.arch == 'x86_64'", text)
            self.assertIn(".github/scripts/install-xpack-gfortran-macos.sh", text)
            self.assertIn('if [ "${{ inputs.arch }}" = "x86_64" ]; then', text)
            self.assertIn("steps.controlled-intel-fc.outputs.runtime_archives", text)

    def test_qt6_builds_use_the_release_artifact_names_and_cli_uploads(self):
        build = (ROOT / ".github/workflows/build-macos.yml").read_text()
        self.assertNotIn("QT_ARTIFACT_SUFFIX", build)
        for name in ("Upload individual binaries", "Upload release tarballs"):
            with self.subTest(step=name):
                body = step(build, name)
                self.assertIn("if: ${{ !inputs.build_only }}", body)
                self.assertNotIn("qt_major", body)
        self.assertIn("if: inputs.signing_mode == 'distribution'", job(build, "sign_distribution"))

    def test_macos_ccache_warmers_use_build_only_and_release_callers_never_do(self):
        warm = (ROOT / ".github/workflows/warm-dependency-caches.yml").read_text()
        for name, output in (("warm-macos-arm64-ccache", "macos_arm64"),
                             ("warm-macos-x86_64-ccache", "macos_x86_64")):
            with self.subTest(job=name):
                body = job(warm, name)
                self.assertIn(
                    f"if: github.ref == 'refs/heads/develop' && needs.detect.outputs.{output} == 'true'",
                    body,
                )
                self.assertIn("save_ccache: true", body)
                self.assertIn("build_only: true", body)
        for filename in ("ci.yml", "release.yml", "public-release.yml", "build-selected-artifacts.yml"):
            with self.subTest(workflow=filename):
                text = (ROOT / ".github/workflows" / filename).read_text()
                self.assertNotIn("build_only", text)

    def test_intel_cache_jobs_outputs_and_summary_are_connected(self):
        warm = (ROOT / ".github/workflows/warm-dependency-caches.yml").read_text()
        self.assertIn("          - macos-x86_64\n", warm)
        self.assertIn("macos_x86_64: ${{ steps.detect.outputs.macos_x86_64 }}", job(warm, "detect"))
        deps = job(warm, "warm-macos-x86_64-deps")
        compiler = job(warm, "warm-macos-x86_64-ccache")
        self.assertIn("needs: detect", deps)
        self.assertIn("needs: [detect, warm-macos-x86_64-deps]", compiler)
        self.assertIn("if: needs.detect.outputs.macos_x86_64 == 'true'", deps)
        self.assertIn("if: github.ref == 'refs/heads/develop' && needs.detect.outputs.macos_x86_64 == 'true'", compiler)
        for body in (deps, compiler):
            self.assertIn("arch: x86_64", body)
            self.assertIn("runner: macos-15-intel", body)
            self.assertIn('deployment_target: "14.4"', body)
            self.assertIn('qt_major: "6"', body)
        self.assertIn("runs-on: macos-15-intel", deps)
        self.assertIn("save_ccache: true", compiler)
        summary = job(warm, "summary")
        self.assertIn("- warm-macos-x86_64-deps", summary)
        self.assertIn("- warm-macos-x86_64-ccache", summary)

    def test_signed_installers_are_smoke_tested_in_jobs_without_signing_credentials(self):
        macos = (ROOT / ".github/workflows/build-macos.yml").read_text()
        for workflow, name, dependency, smoke in (
            (macos, "verify_distribution_package", "sign_distribution", "smoke-macos-release-app.sh"),
            (SIGN, "verify_installed_package", "verify", "smoke-windows-release-install.sh"),
        ):
            with self.subTest(job=name):
                body = job(workflow, name)
                self.assertIn(f"needs: {dependency}", body)
                self.assertIn("uses: actions/download-artifact@", body)
                self.assertIn(smoke, body)
                self.assertNotIn("environment:", body)
                self.assertNotIn("secrets.", body)

    def test_public_release_marks_every_non_ga_channel_prerelease_and_latest_stays_ga_only(self):
        publish = step(PUBLIC, "Publish public GitHub Release")
        self.assertRegex(publish, r'if \[ "\$CHANNEL" != GA \]; then\s+EXPECTED_PRERELEASE=true\s+fi')
        self.assertRegex(publish, r'if \[ "\$CHANNEL" != GA \]; then\s+FLAGS\+=\(--prerelease\)\s+fi')
        self.assertEqual(publish.count("--prerelease"), 1)
        self.assertRegex(
            publish,
            r'LATEST=false\s+if \[ "\$CHANNEL" = GA \] && \[ "\$GA_RELEASE_IS_LATEST" = true \]; then\s+LATEST=true\s+fi',
        )
        self.assertEqual(publish.count("LATEST=true"), 1)
        self.assertIn('FLAGS+=("--latest=$LATEST")', publish)

    def test_publication_environment_and_its_validation_follow_the_channel(self):
        selected = "${{ needs.prepare.outputs.release_channel == 'BETA' && 'beta-release' || 'public-release' }}"
        self.assertIn(f"    environment: {selected}\n", job(PUBLIC, "publish"))
        guard = step(PUBLIC, "Validate final publication environment protection")
        self.assertRegex(
            guard,
            r'ENVIRONMENT=public-release\s+POLICIES=\(\)\s+'
            r'if \[ "\$CHANNEL" = BETA \]; then\s+ENVIRONMENT=beta-release',
        )
        self.assertIn('"repos/$GITHUB_REPOSITORY/environments/$ENVIRONMENT/deployment-branch-policies"', guard)
        self.assertIn('"repos/$GITHUB_REPOSITORY/environments/$ENVIRONMENT"', guard)
        self.assertIn('--channel "$CHANNEL" "${POLICIES[@]}"', guard)
        self.assertLess(PUBLIC.index(guard), PUBLIC.index("\n  macos:\n"))

    def test_betas_publish_validated_macos_packages_with_nothing_replaceable(self):
        identity = step(PUBLIC, "Validate public release tag and source identity")
        self.assertRegex(
            identity,
            r'if \[ "\$CHANNEL" = BETA \]; then\s+echo "macos_sign_mode=validation" >> "\$GITHUB_OUTPUT"',
        )
        self.assertLess(
            identity.index('[ "$CHANNEL" = BETA ]'),
            identity.index('[ "$MACOS_DISTRIBUTION_SIGNING_ENABLED" = true ]'),
        )
        recheck = step(PUBLIC, "Recheck bundle and immutable public tag")
        self.assertRegex(recheck, r'if \[ "\$CHANNEL" = BETA \]; then\s+EXPECTED_MACOS_MODE=unsigned\s+elif')
        publish = step(PUBLIC, "Publish public GitHub Release")
        self.assertIn(".macos_signing.replaceable_assets[]", publish)
        self.assertNotIn("MACOS_MODE", publish)

    def test_a_rerun_compares_every_published_asset_except_the_manifests_replaceable_ones(self):
        publish = step(PUBLIC, "Publish public GitHub Release")
        self.assertIn("mapfile -t REPLACEABLE_NAMES < <(jq -r '.macos_signing.replaceable_assets[]' "
                      "release-bundle/release-manifest.json)", publish)
        preserve = [
            "if printf '%s\\n' \"${REPLACEABLE_NAMES[@]}\" | grep -Fxq \"$name\"; then",
            "if printf '%s\\n' \"${ACTUAL_NAMES[@]}\" | grep -Fxq \"$name\"; then",
            "echo \"Preserving manually replaceable macOS asset: $name\"",
        ]
        self.assertRegex(publish, r"\s+".join(map(re.escape, preserve)))
        self.assertEqual(len(re.findall(r"^\s+continue$", publish, re.M)), 1)
        self.assertEqual(publish.count('cmp "$file"'), 1)

    def test_a_new_release_body_carries_the_change_list_or_keeps_the_generated_notes(self):
        self.assertIn("fetch-depth: 0", job(PUBLIC, "publish"))
        publish = step(PUBLIC, "Publish public GitHub Release")
        self.assertIn("--generate-notes", publish)
        notes = publish[publish.index('if [ "$CREATED" = true ]; then'):]
        self.assertIn('CHANGES=$(python3 .github/scripts/generate-change-list.py \\\n'
                      '              "$GITHUB_REPOSITORY" "$GITHUB_REF_NAME" || true)', notes)
        self.assertRegex(notes, r'if \[ -z "\$CHANGES" \]; then\s+echo "::warning::[^"]*"\s+'
                                r'CHANGES=\$\(gh release view "\$GITHUB_REF_NAME" --json body --jq \.body \|\| true\)')
        # Notes never fail a publication, and a body without changes never replaces GitHub's notes.
        edit = notes.index("gh release edit")
        self.assertRegex(notes[:edit], r'if \[ -z "\$CHANGES" \]; then\s+echo "::warning::[^"]*"\s+else\s+NOTES=\$CHANGES\s')
        self.assertRegex(notes[edit:], r'^gh release edit "\$GITHUB_REF_NAME" --notes-file "\$RUNNER_TEMP/release-notes.md" \\\n'
                                       r'\s+\|\| echo "::warning::[^"]*"\n\s+fi\n')
        self.assertEqual(notes.count("gh release edit"), 1)

    def test_windows_signing_guard_admits_only_rc_and_ga(self):
        guard = step(SIGN, "Require a public RC or GA invocation")
        self.assertIn('test "$(jq -r .channel <<<"$IDENTITY")" = "$CHANNEL"', guard)
        self.assertIn('test "$CHANNEL" = RC || test "$CHANNEL" = GA', guard)
        self.assertLess(SIGN.index(guard), SIGN.index("uses: signpath/github-action-submit-signing-request"))

    def test_dependency_preparation_fails_unless_develop_and_the_source_branch_are_protected(self):
        prepare = job(PREPARE, "prepare")
        self.assertIn("github.ref == 'refs/heads/develop'", prepare.split("\n    steps:\n", 1)[0])
        self.assertEqual(PREPARE.count("ref_protected"), 1)
        self.assertNotIn("continue-on-error", prepare)
        guard = step(PREPARE, "Require protected develop")
        self.assertNotRegex(guard, r"\n        if:")
        self.assertIn("REF_PROTECTED: ${{ github.ref_protected }}", guard)
        self.assertRegex(guard, r'if \[ "\$REF_PROTECTED" != true \]; then\s+echo "::error::[^"]+"\s+exit 1')
        self.assertLess(prepare.index("Require protected develop"), prepare.index("actions/checkout"))
        source = step(PREPARE, "Resolve protected source branch to an exact commit")
        self.assertRegex(
            source,
            r'if \[ "\$\(jq -r \'\.protected\' <<< "\$branch"\)" != true \]; then\s+echo "::error::[^"]+"\s+exit 1',
        )

    def test_both_armhf_distros_build_in_full_ci_and_release(self):
        for filename in ("ci.yml", "release.yml", "public-release.yml"):
            workflow = (ROOT / ".github/workflows" / filename).read_text()
            armhf = job(workflow, "linux-armhf")
            self.assertIn("armhf_distro: [bookworm, trixie]", armhf)
            self.assertIn("armhf_distro: ${{ matrix.armhf_distro }}", armhf)
            self.assertIn("fail-fast: false", armhf)
            self.assertIn("armhf_tests: skip\n", armhf)
            if filename == "ci.yml":
                self.assertIn("    if: needs.prepare.outputs.full_ci == 'true'\n", armhf)
                self.assertIn("full_ci: ${{ steps.scope.outputs.full_ci }}\n", job(workflow, "prepare"))
            else:
                self.assertIn("build_packages: true\n", armhf)
                self.assertIn("image_source: public-release", armhf)
                self.assertIn("needs.prepare.outputs.armhf_trixie_digest", armhf)
                self.assertIn("needs.prepare.outputs.armhf_trixie_cross_digest", armhf)
                aggregate = job(workflow, "candidate-ready" if filename == "release.yml" else "assemble")
                self.assertIn("linux-armhf", aggregate.split("steps:", 1)[0])

    def test_full_artifact_downloads_drop_the_armhf_build_tree(self):
        for workflow, job_name, next_step in ((CANDIDATE, "candidate-ready", "Verify all candidate artifacts"), (PUBLIC, "assemble", "Build corresponding source archive")):
            body = job(workflow, job_name)
            download = body.index("uses: actions/download-artifact@v8\n        with:\n          path: artifacts\n")
            drop = body.index("      - name: Drop the ARMHF build tree\n        run: rm -rf artifacts/armhf-build-tree-bookworm artifacts/armhf-build-tree-trixie\n")
            self.assertLess(download, drop, job_name)
            self.assertLess(drop, body.index(f"      - name: {next_step}\n"), job_name)


if __name__ == "__main__":
    unittest.main()
