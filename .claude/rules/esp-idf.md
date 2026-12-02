---
paths:
  - "components/openindus/**"
  - "main/**"
  - "configs/**"
  - "CMakeLists.txt"
  - "sdkconfig.defaults"
---

# ESP-IDF

- ESP-IDF v5.5, target `esp32s3`. Use its APIs (drivers `driver/*.h`, FreeRTOS, `esp_*`), not deprecated ones (e.g. the new I2C master driver `i2c_new_master_bus`, not `i2c_param_config`).
- Logging: declare `static const char* TAG = "module_name";` before any function and use `ESP_LOGE/W/I/D/V(TAG, ...)`, never `printf` or `puts`. The only exception is the output of console commands (`*CmdCLI.cpp`), which is printed for the user.
- Errors: return `esp_err_t`, `ESP_OK` on success, and check every call:

  ```c
  esp_err_t ret = driver_init();
  if (ret != ESP_OK) {
      ESP_LOGE(TAG, "Init failed: %s", esp_err_to_name(ret));
      return ret;
  }
  ```

- Module-specific code is guarded by the Kconfig symbols, with their `CONFIG_` prefix: `#if defined(CONFIG_OI_CORE)`, `CONFIG_OI_ANALOG_LS`, `CONFIG_MODULE_MASTER`... (`components/openindus/Kconfig.projbuild`).
- Configuration: `sdkconfig.defaults` holds what is common to every module, `configs/sdkconfig.ci.defaults.<module>` what is specific to one. `sdkconfig` is generated, never committed.
- Do not change `components/arduino/` (upstream Arduino core) nor `managed_components/` (component manager).
