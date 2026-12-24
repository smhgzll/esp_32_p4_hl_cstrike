idf_component_register(SRCS "usb_input.c" "hid_mouse.c" "hid_gamepad.c" INCLUDE_DIRS "include"
    PRIV_REQUIRES usb hal soc esp_timer heap)
if(CONFIG_USB_INPUT_FORCE_FULL_SPEED)
    # The host driver resets the controller after a disconnection; the setting has to survive that.
    foreach(fn usb_dwc_hal_init usb_dwc_hal_core_soft_reset)
        target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${fn}")
    endforeach()
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u __wrap_usb_dwc_hal_init")
endif()
