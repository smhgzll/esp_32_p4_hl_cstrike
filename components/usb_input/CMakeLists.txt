idf_component_register(SRCS "usb_input.c" "hid_mouse.c" "hid_gamepad.c" INCLUDE_DIRS "include"
    PRIV_REQUIRES usb hal soc esp_timer heap)
idf_component_get_property(usb_dir usb COMPONENT_DIR)
target_include_directories(${COMPONENT_LIB} PRIVATE "${usb_dir}/private_include")  # hcd.h, ext_hub.h, ext_port.h
if(CONFIG_USB_HOST_HUBS_SUPPORTED)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=ext_hub_request" "-u __wrap_ext_hub_request")
endif()
if(CONFIG_USB_INPUT_FORCE_FULL_SPEED)
    foreach(fn usb_dwc_hal_init hcd_port_command)
        target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${fn}")
    endforeach()
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u __wrap_usb_dwc_hal_init" "-u __wrap_hcd_port_command")
endif()
