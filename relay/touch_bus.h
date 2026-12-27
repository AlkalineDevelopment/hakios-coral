// SPDX-License-Identifier: GPL-2.0-only
// The dedicated RAM relay has no touchscreen client. Keep Linux pinctrl
// from selecting the SE4 SPI state before XNU checks the inherited pins.
// Call once after validating the Coral board and before platform population.
static bool __init coral_reserve_touch_bus(void)
{
    static struct property disabled = {
        .name = "status", .length = sizeof("disabled"), .value = "disabled",
    };
    struct device_node *bus = of_find_node_by_path("/soc/spi@890000");
    struct device_node *touch = NULL;
    u32 reg[2], cs;
    bool ok = false;

    if (!bus || !of_device_is_available(bus) || of_node_check_flag(bus, OF_POPULATED) ||
        !of_device_is_compatible(bus, "qcom,spi-geni") ||
        of_property_count_u32_elems(bus, "reg") != 2 ||
        of_property_read_u32_array(bus, "reg", reg, 2) ||
        reg[0] != 0x890000 || reg[1] != 0x4000 || of_get_available_child_count(bus) != 1)
        goto out;
    touch = of_find_node_by_path("/soc/spi@890000/touchscreen@0");
    if (!touch || !of_device_is_available(touch) ||
        !of_device_is_compatible(touch, "st,fts") ||
        of_property_count_u32_elems(touch, "reg") != 1 ||
        of_property_read_u32(touch, "reg", &cs) || cs)
        goto out;
    // Replace the live OF property object. Never overwrite the underlying
    // flattened tree that the receiver copies from /sys/firmware/fdt.
    ok = !of_update_property(bus, &disabled) && !of_device_is_available(bus);
out:
    of_node_put(touch);
    of_node_put(bus);
    return ok;
}
