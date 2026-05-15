# Public publication checklist

Before pushing or publishing release assets:

- [ ] Source tree contains no client PDFs, logs, local session data, or private paths.
- [ ] `.git` history from local/private development has not been copied into a new public repo unintentionally.
- [ ] `LICENSES/` is present.
- [ ] `NOTICE.md` and license compliance docs are present.
- [ ] x64 package smoke-tested on Windows x64.
- [ ] ARM64 package smoke-tested on Windows ARM64.
- [ ] Release assets have checksums.
- [ ] Release notes state unsigned-package and preview caveats.
