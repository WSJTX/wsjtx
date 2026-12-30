# Signing can change the bundled decoder. Preserve its signature until jt9 is rebuilt.
if ("${JT9}" IS_NEWER_THAN "${BUNDLE_DIR}/jt9")
  file (MAKE_DIRECTORY "${BUNDLE_DIR}")
  file (COPY_FILE "${JT9}" "${BUNDLE_DIR}/jt9" ONLY_IF_DIFFERENT)
endif ()
