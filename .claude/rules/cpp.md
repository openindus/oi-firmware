---
paths:
  - "components/openindus/**/*.cpp"
  - "components/openindus/**/*.hpp"
  - "components/openindus/**/*.h"
  - "main/**/*.cpp"
---

# C++

- Every new file begins with the Doxygen block of the C rule (`@file`, `@brief`, `@author`, `@copyright (c) [2026] OpenIndus, Inc. All rights reserved.`, `@see https://openindus.com`).
- Classes in `PascalCase` (`SensorDriver`), methods and variables in `camelCase` (`readTemperature`), private members prefixed with `_` as in most of the API (`_adc`), macros and constants in `UPPER_CASE`.
- The public API (`components/openindus/api/`) is used by customers with the Arduino API: keep it simple (`begin()`, `read()`, `write()`...), document every public method with Doxygen (`@brief`, `@param`, `@return`), and record any change of behaviour or signature in `CHANGELOG.md` (Breaking changes when it breaks existing code).
- A new public class must also be added to `doxygen/Doxyfile` of oi-docs, and its examples updated.
- Examples (`components/openindus/examples/`) must build: `uv run tools/build_examples.py components/openindus/examples/`.
