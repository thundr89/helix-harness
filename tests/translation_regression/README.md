# Native translation regression checks

Run from the candy repository root with Visual Studio 2022 x64, CMake, the native dependencies in third_party/runtime and both OPUS-MT packs in build/translation. Python with numpy, sentencepiece and onnxruntime is used only for the reference comparison.

```powershell
$out = Join-Path $env:LOCALAPPDATA 'HelixTests/translation'
cmake -S tests/translation_regression -B $out -G "Visual Studio 17 2022" -A x64
cmake --build $out --config Release --target helix_translator_test probe
cmake "-DEXE=$out/Release/helix_translator_test.exe" "-DMODELS=$PWD/build/translation" -P tests/translation_regression/native.cmake
# Optional Python reference comparison
python -I -B -X utf8 tests/translation_regression/compare.py "$out/Release/probe.exe"
```

The runner writes UTF-8 bytes to temporary files, runs the native executable, then compares results with dev/translation/translate.py. The 42 cases cover both directions, repeated requests, the 8192-byte boundary, accents, numbers, CRLF, fences, indentation, paths, URLs, identifiers and JSON.

The native probe uses the same TranslationState as the UI. It cancels a long batch, discards late results and errors, verifies repeated toggling and shutdown, and releases both cached models. It redirects its own model lookup to an empty directory to verify that neither cached direction can still serve requests. Restoring the original path must allow both directions to recover. The installed models are never modified.

Timings are single requests. Peak working set includes both directions in one process. These are diagnostics, not performance thresholds. The probe exercises the native API directly. It does not drive the GUI.
