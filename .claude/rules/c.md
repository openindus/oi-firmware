---
paths:
  - "components/openindus/**/*.c"
  - "components/openindus/**/*.h"
  - "main/**/*.c"
  - "main/**/*.h"
---

# C

- Every new file begins with this Doxygen block:

  ```c
  /**
   * @file filename.c
   * @brief One-line description of the module
   * @author Your Name (your.email@openindus.com)
   * @copyright (c) [2026] OpenIndus, Inc. All rights reserved.
   * @see https://openindus.com
   */
  ```

- Functions and variables in `snake_case` (`discrete_read_input`), macros and constants in `UPPER_CASE` (`MAX_RETRY_COUNT`).
- Functions and variables used in one file only are `static`.
- Headers start with `#pragma once`.
- Driver functions return `esp_err_t` (see the ESP-IDF rule).
- Code that comes from another project (e.g. `drivers/sc16is750`) keeps its license notice.
