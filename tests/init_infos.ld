/* GNU ld host test fragment. Firmware places the table in Flash. */
SECTIONS
{
    .minit ALIGN(4096) :
    {
        __start_init_infos = .;
        KEEP(*(init_infos))
        __stop_init_infos = .;
        /* Keep an empty PE section alive, outside the record span. */
        BYTE(0)
    }
}
INSERT AFTER .data;
