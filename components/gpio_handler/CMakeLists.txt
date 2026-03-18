idf_component_register(
    SRCS "button_handler.c" "event_bus.c"
    INCLUDE_DIRS "include"
    REQUIRES 
        driver
        structure_types
)
