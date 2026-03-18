idf_component_register(
    SRCS "espnow_message_handler.c"
    INCLUDE_DIRS "include"
    REQUIRES 
        structure_types
        data_serialize
        util
)
