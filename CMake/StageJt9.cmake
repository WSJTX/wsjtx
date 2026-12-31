# Signing updates the bundled executable even when it contains an older decoder.
if (NOT EXISTS "${BUNDLE_DIR}/jt9" OR "${JT9}" IS_NEWER_THAN "${STAMP}")
  file (MAKE_DIRECTORY "${BUNDLE_DIR}")
  file (COPY_FILE "${JT9}" "${BUNDLE_DIR}/jt9" ONLY_IF_DIFFERENT)
  file (TOUCH "${STAMP}")
endif ()
