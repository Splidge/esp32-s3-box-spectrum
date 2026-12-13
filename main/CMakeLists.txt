set(sdr "${CMAKE_CURRENT_LIST_DIR}/../third_party/esp-sdr/main")

idf_component_register(
    SRCS main.c sdr.c lcd.c input.c settings.c view.c ui.c
         "${sdr}/common/rx_recalibration.c"
         "${sdr}/common/rx_calibration_state.c"
         "${sdr}/common/rx_gain_verify.c"
         "${sdr}/targets/esp32s3/s3_fft_rnd.S"
         "${sdr}/targets/esp32s3/s3_unpack.S"
    PRIV_INCLUDE_DIRS "." "${sdr}/common"
    PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_ledc esp_driver_spi esp_driver_usb_serial_jtag
                  esp_lcd esp_hw_support esp_phy esp_wifi esp_event nvs_flash esp_timer heap esp-dsp)

# Same private PHY hooks as ESP-SDR's S3 build.
target_link_options(${COMPONENT_LIB} INTERFACE
    "-T${CMAKE_CURRENT_LIST_DIR}/sram_guard.ld"
    "-Wl,--wrap=chip_v7_set_chan_ana"
    "-Wl,--wrap=set_rx_gain_table")
include("${sdr}/common/rx_calibration_link.cmake")
