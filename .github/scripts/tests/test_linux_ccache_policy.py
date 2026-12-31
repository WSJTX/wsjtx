import pathlib
import re
import unittest


REPOSITORY = pathlib.Path(__file__).resolve().parents[3]


class LinuxCcachePolicyTests(unittest.TestCase):
    def read(self, relative_path):
        return (REPOSITORY / relative_path).read_text(encoding="utf-8")

    def sanitizer_step(self, name):
        action = self.read(".github/actions/build-linux-sanitizers/action.yml")
        match = re.search(
            rf"^    - name: {re.escape(name)}\n(?P<body>.*?)(?=^    - |\Z)",
            action,
            re.MULTILINE | re.DOTALL,
        )
        self.assertIsNotNone(match, name)
        return match.group("body")

    def armhf_job(self, name):
        workflow = self.read(".github/workflows/build-linux.yml")
        body = workflow.split(f"\n  {name}:\n", 1)[1]
        following = re.search(r"\n  [A-Za-z0-9_-]+:\n", body)
        return body[:following.start() + 1] if following else body

    def armhf_step(self, name, job="build-armhf"):
        workflow = self.armhf_job(job)
        match = re.search(
            rf"^      - name: {re.escape(name)}\n(?P<body>.*?)(?=^      - |\Z)",
            workflow,
            re.MULTILINE | re.DOTALL,
        )
        self.assertIsNotNone(match, name)
        return match.group("body")

    def assert_cache_tiers(self, text, prefix, qualifier=""):
        primary = (
            f"{prefix}${{{{ steps.image.outputs.ccache_compatibility_id }}}}-"
            "${{ steps.image.outputs.generation }}-"
            f"{qualifier}${{{{ github.sha }}}}"
            "${{ steps.ccache-key.outputs.suffix }}"
        )
        generation = (
            f"{prefix}${{{{ steps.image.outputs.ccache_compatibility_id }}}}-"
            "${{ steps.image.outputs.generation }}-"
        )
        compatible = (
            f"{prefix}${{{{ steps.image.outputs.ccache_compatibility_id }}}}-"
        )
        self.assertIn(f"key: {primary}", text)
        generation_index = text.index(f"          {generation}")
        compatible_index = text.index(f"          {compatible}", generation_index + 1)
        self.assertLess(generation_index, compatible_index)

    def test_normal_cache_prefers_current_image_generation(self):
        action = self.read(".github/actions/build-linux-payload/action.yml")
        self.assert_cache_tiers(action, "ccache-linux-${{ inputs.arch }}-"
                                "${{ inputs.qt_major == '6' && 'qt6-' || '' }}"
                                "${{ inputs.runtime_base == 'jammy-gcc12' && 'jammy-' || '' }}")
        self.assertIn(
            'export CCACHE_COMPILERCHECK="${{ steps.image.outputs.ccache_compiler_check }}"',
            action,
        )
        self.assertIn('if: inputs.runtime_base == \'host\'', action)
        self.assertIn('echo "CC=gcc"', action)
        self.assertIn('echo "CXX=g++"', action)
        self.assertIn(
            "if: inputs.save_ccache == 'true' && steps.image.outputs.recipe_match == 'true' && steps.ccache.outputs.cache-hit != 'true'",
            action,
        )

    def test_stale_recipe_restores_verified_ccache_identity_while_gating_saves(self):
        verifier = self.read(".github/scripts/verify-linux-ci-image.sh")
        self.assertIn("verify_ccache_signature=true", verifier)
        self.assertIn('if [ "$verify_ccache_signature" = true ]; then', verifier)
        self.assertIn(
            'elif [ "${ccache_compatibility_id:-}" = "$expected_ccache_compatibility_id" ]; then',
            verifier,
        )
        armhf_verifier = self.read(".github/scripts/verify-armhf-ci-image.sh")
        self.assertIn(
            'require_equal ccache_compatibility_id "$ccache_compatibility_id" "$actual_ccache_id"',
            armhf_verifier,
        )
        self.assertIn(
            'printf \'%sccache_compiler_check=string:%s\\n\' "$output_prefix" "$compiler_signature_sha256"',
            armhf_verifier,
        )
        payload = self.read(".github/actions/build-linux-payload/action.yml")
        restore_payload = payload.split("    - name: Restore ccache\n", 1)[1].split("\n    - name: ", 1)[0]
        self.assertNotIn("recipe_match", restore_payload)
        sanitizers = self.read(".github/actions/build-linux-sanitizers/action.yml")
        restore_sanitizers = sanitizers.split("    - name: Restore sanitizer objects\n", 1)[1].split("\n    - name: ", 1)[0]
        self.assertNotIn("recipe_match", restore_sanitizers)
        self.assertNotIn("recipe_match", self.armhf_step("Restore armhf ccache"))
        self.assertNotIn("recipe_match", self.armhf_step("Restore compatible armhf ccache"))

    def test_sanitizer_save_requires_trusted_successful_build(self):
        action = self.read(".github/actions/build-linux-sanitizers/action.yml")
        save = self.sanitizer_step("Save sanitizer objects")
        for condition in (
            "inputs.save_ccache == 'true'",
            "github.ref == 'refs/heads/develop'",
            "steps.image.outputs.recipe_match == 'true'",
            "steps.ccache.outputs.cache-hit != 'true'",
        ):
            self.assertIn(condition, save)
        self.assertNotIn("always()", save)
        self.assertNotIn("!cancelled()", save)
        self.assertIn("key: ${{ steps.ccache.outputs.cache-primary-key }}", save)
        self.assertIn("path: ${{ steps.sanitizer.outputs.ccache_dir }}", save)
        self.assertLess(
            action.index("- name: Require sanitizer tests to pass"),
            action.index("- name: Save sanitizer objects"),
        )

    def test_sanitizer_tests_remain_enabled_by_default(self):
        workflow = self.read(".github/workflows/build-linux-sanitizers.yml")
        action = self.read(".github/actions/build-linux-sanitizers/action.yml")
        self.assertRegex(
            workflow,
            r"      run_tests:\n(?:        .*\n)*?        type: boolean\n        default: true",
        )
        self.assertRegex(
            action,
            r'  run_tests:\n(?:    .*\n)*?    default: "true"',
        )
        self.assertIn("run_tests: ${{ inputs.run_tests }}", workflow)
        self.assertIn("    timeout-minutes: 180", workflow)

    def test_build_only_sanitizer_keeps_test_targets_and_instrumentation(self):
        configure = self.sanitizer_step("Configure sanitizer build")
        self.assertIn("-DWSJT_ENABLE_TESTS=ON", configure)
        self.assertIn("-DWSJT_ENABLE_GUI_SMOKE_TESTS=ON", configure)
        for name in (
            "Configure sanitizer build",
            "Build sanitizer targets",
            "Verify sanitizer instrumentation",
        ):
            self.assertNotIn("inputs.run_tests", self.sanitizer_step(name))
        for name in (
            "Prepare test scratch directory",
            "Run tests",
            "Publish test summary",
            "Upload test results",
            "Require sanitizer tests to pass",
        ):
            with self.subTest(step=name):
                self.assertIn("inputs.run_tests == 'true'", self.sanitizer_step(name))
        enforce = self.sanitizer_step("Require sanitizer tests to pass")
        self.assertIn("always()", enforce)
        self.assertIn('steps.ctest.outcome }}" != "success"', enforce)
        self.assertIn("exit 1", enforce)

    def test_sanitizer_cache_keeps_profile_and_generation(self):
        action = self.read(".github/actions/build-linux-sanitizers/action.yml")
        self.assert_cache_tiers(
            action,
            "ccache-linux-x86_64-${{ steps.sanitizer.outputs.cache_key }}-",
        )
        self.assertIn(
            'export CCACHE_COMPILERCHECK="${{ steps.image.outputs.ccache_compiler_check }}"',
            action,
        )

    def test_sanitizer_ccache_cap_applies_only_to_the_trim_cleanup(self):
        resolve = self.sanitizer_step("Resolve sanitizer configuration")
        asan = resolve.split("          asan-ubsan)\n", 1)[1].split("            ;;\n", 1)[0]
        tsan = resolve.split("          tsan)\n", 1)[1].split("            ;;\n", 1)[0]
        self.assertIn('echo "ccache_max_size=3G" >> "$GITHUB_OUTPUT"', asan)
        self.assertIn('echo "ccache_max_size=5G" >> "$GITHUB_OUTPUT"', tsan)
        configure = self.sanitizer_step("Configure ccache")
        environment = configure.split("        {\n", 1)[1].split('        } >> "$GITHUB_ENV"\n', 1)[0]
        self.assertIn('echo "CCACHE_TRIM_SINCE=$(date +%s)"', environment)
        self.assertNotIn("CCACHE_MAXSIZE", configure, "a capped build evicts objects as it compiles")
        trim = self.sanitizer_step("Trim sanitizer objects")
        self.assertIn("        MAX_SIZE: ${{ steps.sanitizer.outputs.ccache_max_size }}\n", trim)
        self.assertIn('        CCACHE_MAXSIZE="${MAX_SIZE:?}" ccache --cleanup\n', trim)
        # Only the trim's cleanup sees the cap, and nothing writes it into the saved ccache.conf.
        action = self.read(".github/actions/build-linux-sanitizers/action.yml")
        code = "\n".join(line for line in action.splitlines() if not line.lstrip().startswith("#"))
        self.assertEqual(code.count("CCACHE_MAXSIZE"), 1)
        self.assertEqual(code.count("ccache_max_size"), 3)
        self.assertEqual(re.findall(r"--max-size|ccache +-M\b|\bmax_size *=", code), [])

    def test_sanitizer_trim_runs_exactly_when_the_save_runs(self):
        action = self.read(".github/actions/build-linux-sanitizers/action.yml")
        trim = self.sanitizer_step("Trim sanitizer objects")
        save = self.sanitizer_step("Save sanitizer objects")
        condition = re.compile(r"^      if: (.+)$", re.MULTILINE)
        self.assertEqual(condition.findall(trim), condition.findall(save))
        self.assertEqual(len(condition.findall(save)), 1)
        self.assertIn("      continue-on-error: true\n", trim)
        self.assertNotIn("continue-on-error", save)
        self.assertLess(
            action.index("- name: Require sanitizer tests to pass"),
            action.index("- name: Trim sanitizer objects"),
        )
        steps = re.findall(r"^    - name: (.+)$", action, re.MULTILINE)
        self.assertEqual(steps[steps.index("Trim sanitizer objects") + 1], "Save sanitizer objects")
        self.assertIn("BUILD_DIR: ${{ steps.sanitizer.outputs.build_dir }}", trim)
        commands = [
            'rm -rf "${GITHUB_WORKSPACE:?}/${BUILD_DIR:?}"',
            'ccache --evict-older-than "$(( $(date +%s) - ${CCACHE_TRIM_SINCE:?} + 60 ))s"',
            'CCACHE_MAXSIZE="${MAX_SIZE:?}" ccache --cleanup',
            "ccache --show-stats",
            "df -h",
        ]
        positions = [trim.index(f"        {command}\n") for command in commands]
        self.assertEqual(positions, sorted(positions))

    def test_no_step_after_the_trim_reads_the_build_directory(self):
        action = self.read(".github/actions/build-linux-sanitizers/action.yml")
        after_trim = action.split("    - name: Trim sanitizer objects\n", 1)[1]
        after_trim = after_trim.split("\n    - name: ", 1)[1]
        for reference in ("build_dir", "wsjtx-sanitizer-build", "wsjtx-tsan-build", "working-directory"):
            with self.subTest(reference=reference):
                self.assertNotIn(reference, after_trim)
        self.assertIn('Path(os.environ["RUNNER_TEMP"]) / "sanitizer-ccache-stats.txt"', after_trim)
        build = self.read(".github/workflows/build-linux-sanitizers.yml").split("\n  build:\n", 1)[1]
        steps = re.findall(r"^      - (?:uses|name|run): (.+)$", build, re.MULTILINE)
        self.assertEqual(steps[-1], "./.github/actions/build-linux-sanitizers")

    def test_selected_artifacts_save_linux_ccache_only_on_develop(self):
        workflow = self.read(".github/workflows/build-selected-artifacts.yml")
        jobs = re.split(r"\n  (?=[A-Za-z0-9_-]+:\n)", workflow.split("\njobs:\n", 1)[1])
        linux = [body for body in jobs if "uses: ./.github/workflows/build-linux.yml" in body]
        self.assertEqual(len(linux), 4)
        for body in linux:
            with self.subTest(job=body.split(":", 1)[0]):
                self.assertIn("      save_ccache: ${{ github.ref == 'refs/heads/develop' }}\n", body)
        self.assertEqual(re.findall(r"save_ccache: (?:true|\$\{\{ true \}\})", workflow), [])

    def test_armhf_checks_generation_on_default_branch_before_compatible_fallback(self):
        current = self.armhf_step("Restore armhf ccache")
        fallback = self.armhf_step("Restore compatible armhf ccache")
        prefix = "${{ steps.image.outputs.ccache_compatibility_id }}-"
        self.assertNotIn(prefix + "\n", current)
        self.assertIn(prefix + "${{ steps.image.outputs.generation }}-\n", current)
        self.assertIn("if: steps.ccache.outputs.cache-primary-key != '' && steps.ccache.outputs.cache-matched-key == ''", fallback)
        self.assertIn(prefix + "\n", fallback)
        self.assertIn("key: ${{ steps.ccache.outputs.cache-primary-key }}", fallback)

    def test_armhf_verifies_and_forwards_cache_identity(self):
        workflow = self.read(".github/workflows/build-linux.yml")
        self.assert_cache_tiers(workflow, "ccache-linux-armhf-"
                                "${{ inputs.qt_major == '6' && 'qt6-' || '' }}"
                                "${{ inputs.armhf_distro }}-",
                                "${{ env.ARMHF_PACKAGE_ONLY == 'true' && 'package-' || '' }}")
        self.assertIn(
            "verify-armhf-ci-image.sh cross-builder armhf", workflow
        )
        self.assertIn("verify-armhf-ci-image.sh runtime armhf", workflow)
        self.assertIn(
            "CROSS_BUILDER_IMAGE: ${{ needs.resolve-image.outputs.cross_image_reference }}",
            workflow,
        )
        for name, job in (
            ("Inspect ARMHF image pair", "build-armhf"),
            ("Verify emulated ARMHF execution", "test-armhf"),
            ("Validate ARMHF runtime and packages", "test-armhf"),
            ("Test ARMHF shared-memory allocation failure", "test-armhf"),
        ):
            with self.subTest(step=name):
                self.assertIn(
                    "RUNTIME_IMAGE: ${{ needs.resolve-image.outputs.image_reference }}",
                    self.armhf_step(name, job),
                )
        self.assertIn("build-linux-armhf-cross.sh", workflow)
        self.assertIn("validate-linux-armhf-runtime.sh", workflow)
        self.assertIn("HAMLIB_BRANCH: ${{ inputs.hamlib_branch }}", workflow)
        self.assertIn("CCACHE_COMPILERCHECK: ${{ steps.image.outputs.ccache_compiler_check }}", workflow)
        self.assertIn("-e CCACHE_COMPILERCHECK", workflow)
        self.assertIn("-e WSJTX_CI_IMAGE_ALLOW_RECIPE_MISMATCH", workflow)
        self.assertIn("cross_recipe_match", workflow)
        self.assertIn("runtime_recipe_match", workflow)

    def test_armhf_build_only_preserves_compilation_audits_and_pair_verification(self):
        workflow = self.read(".github/workflows/build-linux.yml")
        self.assertEqual(len(re.findall(
            r"      armhf_build_only:\n(?:        .*\n)*?        type: boolean\n        default: false",
            workflow,
        )), 2)
        self.assertIn('if [ "$ARMHF_BUILD_ONLY" = true ] && [ "$ARCH" != armhf ]; then', workflow)
        for name in ("Inspect ARMHF image pair", "Cross-build ARMHF binaries"):
            self.assertNotIn("if:", self.armhf_step(name))
        compile_step = self.armhf_step("Cross-build ARMHF binaries")
        self.assertIn("ARMHF_BUILD_ONLY: ${{ inputs.armhf_build_only }}", compile_step)
        self.assertIn("-e ARMHF_BUILD_ONLY", compile_step)
        self.assertIn("ARMHF_PACKAGE_ONLY: ${{ !inputs.armhf_build_only && inputs.armhf_tests == 'skip' }}", self.armhf_job("build-armhf"))
        self.assertIn("-e ARMHF_PACKAGE_ONLY", compile_step)
        script = self.read(".github/scripts/build-linux-armhf-cross.sh")
        self.assertIn('-DWSJT_ARMHF_PACKAGE_ONLY="$ARMHF_PACKAGE_ONLY"', script)
        self.assertIn("-DWSJT_ENABLE_TESTS=ON", script)
        skip_install = script.index('if [ "$ARMHF_BUILD_ONLY" = true ]; then', script.index("cmake --build"))
        for audit in ("validate_linux_build_executables", ".github/scripts/audit-armhf-cross-build.sh"):
            self.assertLess(script.index(audit), skip_install)
        self.assertLess(skip_install, script.index("cmake --install"))
        self.assertIn("exit 0", script[skip_install:script.index("cmake --install")])

    def test_armhf_build_only_skips_runtime_and_artifact_steps(self):
        test_job = self.armhf_job("test-armhf")
        self.assertIn("    if: inputs.arch == 'armhf' && !inputs.armhf_build_only\n", test_job)
        for name in (
            "Validate ARMHF runtime and packages", "Publish armhf test summary",
            "Upload armhf AppImage startup diagnostics", "Upload .deb", "Upload RPM",
            "Upload AppImage", "Upload build artifacts", "Upload test results",
            "Upload release tarballs",
        ):
            with self.subTest(step=name):
                self.assertIn(f"      - name: {name}\n", test_job)
                self.assertNotIn(f"      - name: {name}\n", self.armhf_job("build-armhf"))
        for name in ("Pack ARMHF build tree", "Upload ARMHF build tree"):
            with self.subTest(step=name):
                self.assertIn("if: ${{ !inputs.armhf_build_only }}", self.armhf_step(name))

    def test_armhf_runtime_uses_the_cross_build_tree_on_x86_64(self):
        build_job = self.armhf_job("build-armhf")
        test_job = self.armhf_job("test-armhf")
        self.assertIn("    runs-on: ubuntu-24.04\n", build_job)
        self.assertIn("    runs-on: ubuntu-24.04\n", test_job)
        self.assertIn("    needs: [resolve-image, build-armhf]\n", test_job)
        self.assertNotIn("validate-linux-armhf-runtime.sh", build_job)
        pack = self.armhf_step("Pack ARMHF build tree")
        self.assertIn(
            "sudo tar --create --file armhf-build-tree-${{ inputs.armhf_distro }}.tar --exclude='wsjtx-build/*.o' --exclude='wsjtx-build/*.a' wsjtx-build AppDir\n",
            pack,
        )
        self.assertLess(build_job.index("- name: Save armhf ccache"), build_job.index("- name: Pack ARMHF build tree"))
        for step in ("actions/checkout@", "docker/login-action@"):
            self.assertIn(step, test_job)
        preflight = "Verify emulated ARMHF execution"
        self.assertLess(test_job.index("docker/login-action@"), test_job.index("- name: Set up ARMv7 QEMU"))
        self.assertLess(test_job.index("- name: Set up ARMv7 QEMU"), test_job.index(f"- name: {preflight}"))
        self.assertLess(test_job.index(f"- name: {preflight}"), test_job.index("- name: Download ARMHF build tree"))
        verification = self.armhf_step(preflight, "test-armhf")
        self.assertNotIn("        if:", verification)
        self.assertIn('docker run --rm --platform linux/arm/v7 "$RUNTIME_IMAGE" getconf LONG_BIT', verification)
        self.assertIn('if [ "$bits" != 32 ]; then', verification)
        runtime_step = self.armhf_step("Validate ARMHF runtime and packages", "test-armhf")
        self.assertIn("bash .github/scripts/validate-linux-armhf-runtime.sh", runtime_step)
        for fragment in ("docker run --rm --platform linux/arm/v7", '-v "${GITHUB_WORKSPACE}:/work"', "-w /work", "-e BUILD_PACKAGES", "-e ARMHF_TESTS"):
            self.assertIn(fragment, runtime_step)
        for name in ("Publish armhf test summary", "Upload test results"):
            self.assertIn("        if: ${{ always() && inputs.armhf_tests != 'skip' }}\n", self.armhf_step(name, "test-armhf"))
        for name, artifact in (
            ("Upload .deb", "wsjtx-${{ inputs.version }}-linux-armhf-${{ inputs.armhf_distro }}-deb"),
            ("Upload RPM", "wsjtx-${{ inputs.version }}-linux-armhf-${{ inputs.armhf_distro }}-rpm"),
            ("Upload AppImage", "wsjtx-${{ inputs.version }}-linux-armhf-${{ inputs.armhf_distro }}-AppImage"),
        ):
            self.assertIn(f"          name: {artifact}\n", self.armhf_step(name, "test-armhf"))
        self.assertIn("name: armhf-build-tree-${{ inputs.armhf_distro }}\n", self.armhf_step("Upload ARMHF build tree"))
        self.assertIn("name: armhf-build-tree-${{ inputs.armhf_distro }}\n", self.armhf_step("Download ARMHF build tree", "test-armhf"))
        self.assertIn("tar --extract --file armhf-build-tree-${{ inputs.armhf_distro }}.tar", self.armhf_step("Unpack ARMHF build tree", "test-armhf"))
        self.assertLess(test_job.index("- name: Unpack ARMHF build tree"), test_job.index("- name: Validate ARMHF runtime and packages"))
        runtime = self.read(".github/scripts/validate-linux-armhf-runtime.sh")
        self.assertIn('ctest --parallel 3 "${filters[@]}" --output-on-failure', runtime)
        self.assertNotIn("--exclude-regex", runtime)

    def test_armhf_execution_uses_qemu_for_every_profile(self):
        qemu = self.armhf_step("Set up ARMv7 QEMU", "test-armhf")
        self.assertNotIn("        if:", qemu)
        self.assertIn("uses: docker/setup-qemu-action@", qemu)
        self.assertIn("platforms: linux/arm/v7", qemu)
        self.assertRegex(qemu, r"image: tonistiigi/binfmt:[^\s]+@sha256:[0-9a-f]{64}\n")
        runtime = self.armhf_step("Validate ARMHF runtime and packages", "test-armhf")
        self.assertIn("ARMHF_TESTS: ${{ inputs.armhf_tests }}", runtime)
        self.assertIn("BUILD_PACKAGES: ${{ inputs.build_packages }}", runtime)
        self.assertIn('ARMHF_EMULATED: "true"', runtime)
        self.assertIn("-e ARMHF_EMULATED", runtime)
        summary = self.armhf_step("Record ARMHF package smoke coverage", "test-armhf")
        self.assertIn("if: inputs.armhf_tests == 'skip'", summary)

    def test_clean_deb_install_gates_uploads_without_ci_libraries(self):
        runtime = self.armhf_job("test-armhf")
        install = self.armhf_step("Install and start the Debian package in a clean target OS", "test-armhf")
        self.assertIn('"arm32v7/debian:${ARMHF_DISTRO}"', install)
        self.assertIn('bash /validate.sh /packages/wsjtx.deb "$ARMHF_DISTRO" armhf /logs', install)
        self.assertIn('mkdir -p deb-install-check', install)
        self.assertIn('${GITHUB_WORKSPACE}/deb-install-check:/logs', install)
        self.assertNotIn('wsjtx-build/deb-install-check', runtime)
        mounts = [line.strip() for line in install.splitlines() if line.strip().startswith("-v ")]
        self.assertEqual(len(mounts), 3)
        for destination in ("/packages/wsjtx.deb:ro", "/validate.sh:ro", "/logs"):
            self.assertTrue(any(destination in mount for mount in mounts))
        self.assertNotIn("LD_LIBRARY_PATH", install)
        self.assertNotIn("continue-on-error", install)
        for upload in ("Upload .deb", "Upload RPM", "Upload AppImage", "Upload release tarballs"):
            self.assertLess(runtime.index("id: deb-install"), runtime.index(f"- name: {upload}"))
            self.assertIn("if: inputs.build_packages", self.armhf_step(upload, "test-armhf"))
            self.assertNotIn("always()", self.armhf_step(upload, "test-armhf"))

    def test_armhf_build_only_save_requires_trusted_successful_audits(self):
        save = self.armhf_step("Save armhf ccache")
        self.assertIn("(!inputs.armhf_build_only || github.ref == 'refs/heads/develop')", save)
        self.assertIn("inputs.save_ccache", save)
        self.assertIn("steps.image.outputs.recipe_match == 'true'", save)
        self.assertIn("steps.ccache.outputs.cache-primary-key != ''", save)
        self.assertIn("steps.ccache.outputs.cache-hit != 'true'", save)
        self.assertIn("steps.ccache-compatible.outputs.cache-hit != 'true'", save)
        self.assertIn("key: ${{ steps.ccache.outputs.cache-primary-key }}", save)
        self.assertNotIn("always()", save)
        self.assertNotIn("!cancelled()", save)
        build_job = self.armhf_job("build-armhf")
        self.assertLess(build_job.index("- name: Cross-build ARMHF binaries"), build_job.index("- name: Save armhf ccache"))

    def test_release_requires_pinned_armhf_pair_without_stale_recipe_fallback(self):
        workflow = self.read(".github/workflows/release.yml")
        armhf_job = workflow.split("  linux-armhf:\n", 1)[1].split(
            "\n  windows:\n", 1
        )[0]
        self.assertNotIn("allow_stale_image: true", armhf_job)
        self.assertIn("image_source: public-release", armhf_job)
        self.assertIn("image_digest: ${{ matrix.armhf_distro == 'trixie' && needs.prepare.outputs.armhf_trixie_digest || needs.prepare.outputs.armhf_digest }}", armhf_job)
        self.assertIn("armhf_cross_image_digest: ${{ matrix.armhf_distro == 'trixie' && needs.prepare.outputs.armhf_trixie_cross_digest || needs.prepare.outputs.armhf_cross_digest }}", armhf_job)


if __name__ == "__main__":
    unittest.main()
