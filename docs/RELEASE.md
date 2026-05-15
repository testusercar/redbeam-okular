# Release process

1. Build and smoke-test x64 and ARM64 locally or in CI.
2. Create portable ZIPs with `packaging/windows/package-portable.ps1`.
3. Confirm checksums and run the publication checklist.
4. Tag the exact source used for binaries.
5. Create a draft GitHub Release and upload both architecture ZIPs.
6. Publish the release only after clean-machine smoke testing.

Example:

```powershell
git tag -a v0.1.0-preview.1 -m "Redbeam Okular 0.1.0 preview"
git push origin main --tags
gh release create v0.1.0-preview.1 .\artifacts\*.zip .\artifacts\*.sha256 --draft --title "Redbeam Okular 0.1.0 Preview" --notes-file REDBEAM_RELEASE_NOTES.md
```
