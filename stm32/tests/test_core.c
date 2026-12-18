#include "mppt_core.h"
#include "mppt_storage.h"
#include "mppt_protocol.h"
#include "mppt_sensor.h"
#include "mppt_esp_link.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static MpptMeasurements sample(uint32_t now, uint32_t hv, uint32_t lv, int32_t current)
{
    MpptMeasurements m = {0};
    m.sample_ms = now;
    m.hv_mv = hv;
    m.lv_mv = lv;
    m.inductor_ma = current;
    m.battery_temp_cC = 2500;
    m.mcu_temp_cC = 3000;
    m.valid = 1U;
    return m;
}

static void step(MpptController *s, MpptConfig *c, uint32_t now,
                 uint32_t hv, uint32_t lv, int32_t current, uint8_t armed,
                 MpptActuators *out)
{
    MpptMeasurements m = sample(now, hv, lv, current);
    Mppt_Step(s, c, &m, now, armed, out);
}

static void test_profiles_and_lock(void)
{
    MpptBatteryProfile p;
    MpptController s = {0};
    MpptActuators o;
    MpptConfig c = Mppt_DefaultConfig(MPPT_MODE_BUCK);
    assert(Mppt_ConfigValid(&c));
    assert(Mppt_Profile(&c, &p));
    assert(p.topping_mv == 14400U && p.float_mv == 13800U);
    assert(p.absolute_max_mv == 14700U && p.float_enabled);
    assert(!c.request_power && !c.request_load && !c.request_usb);
    c.request_power = 1U;
    c.request_load = 1U;
    c.request_usb = 1U;
    for (uint32_t t = 0U; t <= 80000U; t += 100U)
        step(&s, &c, t, 20000U, 13000U, 0, 0U, &o);
    assert(o.bridge_enable == 0U && o.load_enable == 0U && o.usb_enable == 0U);
    assert(s.fault_latch == 0U);
    c.battery_type = MPPT_BAT_LFP;
    c.cells = 4U;
    assert(Mppt_ConfigValid(&c) && Mppt_Profile(&c, &p));
    assert(p.topping_mv == 14200U && !p.float_enabled &&
           p.charge_temp_min_cC == 0);
    c.battery_type = MPPT_BAT_NMC;
    c.cells = 3U;
    assert(Mppt_ConfigValid(&c) && Mppt_Profile(&c, &p));
    assert(p.topping_mv == 12600U && !p.float_enabled);
    c.battery_type = MPPT_BAT_NMC_HV;
    assert(Mppt_ConfigValid(&c) && Mppt_Profile(&c, &p));
    assert(p.topping_mv == 13050U);
    c.cells = 4U;
    assert(!Mppt_ConfigValid(&c)); /* Absolute max exceeds the low-side limit. */
}

static void test_buck_and_faults(void)
{
    MpptController s = {0};
    MpptActuators o;
    MpptConfig c = Mppt_DefaultConfig(MPPT_MODE_BUCK);
    c.request_power = 1U;
    for (uint32_t t = 0U; t <= 2200U; t += 100U)
        step(&s, &c, t, 22000U, 13000U, t >= 2100U ? 100 : 0, 1U, &o);
    assert(o.bridge_enable && o.flow == MPPT_FLOW_BUCK);
    assert(o.duty_permille >= c.duty_min_permille &&
           o.duty_permille <= c.duty_max_permille);
    step(&s, &c, 2300U, 22000U, 13000U, 2100, 1U, &o);
    assert((o.fault_latch & MPPT_FAULT_CURRENT) && !o.bridge_enable);
    step(&s, &c, 2400U, 22000U, 13000U, 0, 1U, &o);
    assert(o.fault_latch && !o.bridge_enable); /* Fault is latched. */
}

static void test_boost_and_auto(void)
{
    MpptController s = {0};
    MpptActuators o;
    MpptConfig c = Mppt_DefaultConfig(MPPT_MODE_BOOST);
    c.request_power = 1U;
    for (uint32_t t = 0U; t <= 2200U; t += 100U)
        step(&s, &c, t, 13000U, 9000U, t >= 2100U ? -100 : 0, 1U, &o);
    assert(o.bridge_enable && o.flow == MPPT_FLOW_BOOST);
    assert(!o.load_enable && !o.usb_enable);
    Mppt_Init(&s, 0U);
    c = Mppt_DefaultConfig(MPPT_MODE_AUTO);
    c.request_power = 1U;
    for (uint32_t t = 0U; t <= 2200U; t += 100U)
        step(&s, &c, t, 10000U, 13000U, t >= 2100U ? -100 : 0, 1U, &o);
    assert(o.bridge_enable && o.flow == MPPT_FLOW_BOOST);
}

static void test_bad_samples_and_config(void)
{
    MpptController s = {0};
    MpptActuators o;
    MpptConfig c = Mppt_DefaultConfig(MPPT_MODE_BUCK);
    MpptMeasurements m = sample(0U, 20000U, 13000U, 0);
    c.current_limit_ma = 3000U;
    Mppt_Step(&s, &c, &m, 0U, 1U, &o);
    assert(o.fault_latch & MPPT_FAULT_CONFIG);
    Mppt_Init(&s, 0U);
    c.current_limit_ma = 2000U;
    Mppt_Step(&s, &c, &m, 1101U, 1U, &o);
    assert(o.fault_latch & MPPT_FAULT_SENSOR);
    Mppt_Init(&s, 0U);
    m = sample(0U, 39000U, 13000U, 0);
    Mppt_Step(&s, &c, &m, 0U, 1U, &o);
    assert(o.fault_latch & MPPT_FAULT_HV_OV);
    Mppt_Init(&s, 0U);
    m = sample(0U, 20000U, 15000U, 0);
    Mppt_Step(&s, &c, &m, 0U, 1U, &o);
    assert(o.fault_latch & MPPT_FAULT_LV_OV);
    Mppt_Init(&s, 0U);
    m = sample(0U, 20000U, 13000U, 0);
    m.battery_temp_cC = -2000;
    Mppt_Step(&s, &c, &m, 0U, 1U, &o);
    assert(o.fault_latch & MPPT_FAULT_TEMP);
}

static void test_fault_matrix(void)
{
    MpptController s = {0};
    MpptActuators o;
    MpptConfig c = Mppt_DefaultConfig(MPPT_MODE_BUCK);
    MpptMeasurements m = sample(0U, 20000U, 13000U, -2100);
    Mppt_Step(&s, &c, &m, 0U, 1U, &o);
    assert((o.fault_latch & MPPT_FAULT_CURRENT) && !o.bridge_enable);
    Mppt_Init(&s, 0U);
    m = sample(0U, 20000U, 13000U, 0);
    m.load_ma = 2100;
    Mppt_Step(&s, &c, &m, 0U, 1U, &o);
    assert(o.fault_latch & MPPT_FAULT_CURRENT);
    Mppt_Init(&s, 0U);
    m = sample(0U, 20000U, 13000U, 0);
    m.mcu_temp_cC = 8100;
    Mppt_Step(&s, &c, &m, 0U, 1U, &o);
    assert(o.fault_latch & MPPT_FAULT_TEMP);
    Mppt_Init(&s, 0U);
    m = sample(0U, 20000U, 13000U, 0);
    m.valid = 0U;
    Mppt_Step(&s, &c, &m, 1100U, 1U, &o);
    assert(o.fault_latch & MPPT_FAULT_SENSOR);
    Mppt_Init(&s, 0U);
    for (uint32_t t = 0U; t <= 11000U; t += 100U)
        step(&s, &c, t, 20000U, 14500U, 600, 0U, &o);
    assert((o.fault_latch & MPPT_FAULT_HS_SHORT) && !o.bridge_enable);
}

static void test_power_loss_and_startup(void)
{
    MpptController s = {0};
    MpptActuators o;
    MpptConfig c = Mppt_DefaultConfig(MPPT_MODE_BUCK);
    c.request_power = 1U;
    for (uint32_t t = 0U; t <= 2200U; t += 100U)
        step(&s, &c, t, 22000U, 13000U, t >= 2100U ? 100 : 0, 1U, &o);
    assert(o.bridge_enable);
    step(&s, &c, 2300U, 0U, 13000U, 0, 1U, &o);
    assert(!o.bridge_enable && o.power_state == MPPT_POWER_OFF && !o.fault_latch);
    Mppt_Init(&s, 0U);
    for (uint32_t t = 0U; t <= 5200U; t += 100U)
        step(&s, &c, t, 22000U, 13000U, 0, 1U, &o);
    assert((o.fault_latch & MPPT_FAULT_STARTUP) && !o.bridge_enable);
}

static void test_load_and_rollover(void)
{
    MpptController s = {0};
    MpptActuators o;
    MpptConfig c = Mppt_DefaultConfig(MPPT_MODE_BUCK);
    c.request_load = c.request_usb = 1U;
    step(&s, &c, 60000U, 20000U, 13000U, 0, 1U, &o);
    assert(o.load_enable && o.usb_enable && !o.bridge_enable);
    step(&s, &c, 60100U, 20000U, 11000U, 0, 1U, &o);
    assert(!o.load_enable && !o.usb_enable);
    Mppt_Init(&s, UINT32_MAX - 200U);
    step(&s, &c, UINT32_MAX - 100U, 20000U, 13000U, 0, 0U, &o);
    step(&s, &c, 100U, 20000U, 13000U, 0, 0U, &o);
    assert(s.fault_latch == 0U);
}

static void test_storage_power_cut(void)
{
    MpptConfig saved = Mppt_DefaultConfig(MPPT_MODE_BUCK);
    MpptConfig restored;
    uint8_t a[MPPT_STORE_SLOT_BYTES], b[MPPT_STORE_SLOT_BYTES];
    uint32_t sequence = 0U;
    memset(a, 0xFF, sizeof(a));
    memset(b, 0xFF, sizeof(b));
    assert(Mppt_StoreSelect(a, b, MPPT_MODE_BUCK, &restored, &sequence) == 2U);
    assert(sequence == 1U && !restored.request_power);
    saved.request_power = saved.request_load = saved.request_usb = 1U;
    assert(Mppt_StoreEncode(&saved, 1U, a));
    assert(Mppt_StoreSelect(a, b, MPPT_MODE_BUCK, &restored, &sequence) == 0U);
    assert(sequence == 2U && !restored.request_power &&
           !restored.request_load && !restored.request_usb);
    saved.capacity_ah = 70U;
    assert(Mppt_StoreEncode(&saved, 2U, b));
    b[24] = 0xFFU; /* Commit marker interrupted. */
    assert(Mppt_StoreSelect(a, b, MPPT_MODE_BUCK, &restored, &sequence) == 0U);
    assert(restored.capacity_ah == 50U);
    assert(Mppt_StoreEncode(&saved, 2U, b));
    assert(Mppt_StoreSelect(a, b, MPPT_MODE_BUCK, &restored, &sequence) == 1U);
    assert(restored.capacity_ah == 70U);
    b[16] ^= 1U; /* CRC catches corruption. */
    assert(Mppt_StoreSelect(a, b, MPPT_MODE_BUCK, &restored, &sequence) == 0U);
}

static void test_protocol_safety(void)
{
    MpptConfig c = Mppt_DefaultConfig(MPPT_MODE_BUCK);
    MpptCommand command;
    const char *line = "V1 ENABLE POWER\r\n";
    assert(Mppt_ParseCommand(line, strlen(line), &command));
    assert(Mppt_ApplyCommand(&c, &command, 0U, 1U) == MPPT_PROTO_LOCKED);
    assert(!c.request_power);
    assert(Mppt_ApplyCommand(&c, &command, 1U, 1U) == MPPT_PROTO_OK);
    assert(c.request_power);
    line = "V1 SET LIMIT 3000";
    assert(Mppt_ParseCommand(line, strlen(line), &command));
    assert(Mppt_ApplyCommand(&c, &command, 1U, 1U) == MPPT_PROTO_BAD);
    assert(c.current_limit_ma == 2000U);
    line = "V1 SET MODE 3";
    assert(!Mppt_ParseCommand(line, strlen(line), &command));
    line = "V2 ENABLE POWER";
    assert(!Mppt_ParseCommand(line, strlen(line), &command));
    line = "V1 SAVE";
    assert(Mppt_ParseCommand(line, strlen(line), &command));
    assert(Mppt_ApplyCommand(&c, &command, 1U, 0U) == MPPT_PROTO_LOCKED);
    assert(Mppt_ApplyCommand(&c, &command, 1U, 1U) == MPPT_PROTO_OK);
    line = "V1 SET CELLS -1";
    assert(!Mppt_ParseCommand(line, strlen(line), &command));
    line = "V1 SET CAPACITY 999999999999999999999999";
    assert(!Mppt_ParseCommand(line, strlen(line), &command));
    line = "V1 ENABLE POWER extra";
    assert(!Mppt_ParseCommand(line, strlen(line), &command));
}

static void test_adc_validation(void)
{
    uint16_t raw[MPPT_ADC_CHANNELS] = {1500U, 2200U, 400U, 400U,
                                       2048U, 1500U, 1500U};
    MpptSensorValues converted;
    uint32_t vdda = 0U;
    assert(Mppt_ValidateAdc(raw, 1500U, 1000U, 2000U, &vdda) == 0U);
    assert(vdda == 3000U);
    assert(Mppt_ConvertAdc(raw, vdda, 400U, 400U, 1000U, 2000U,
                           &converted));
    assert(converted.lv_mv > 20700U && converted.lv_mv < 20800U);
    assert(converted.hv_mv > 30300U && converted.hv_mv < 30500U);
    assert(converted.load_ma == 0 && converted.inductor_ma == 0);
    assert(converted.battery_temp_cC > 2400 &&
           converted.battery_temp_cC < 2600);
    raw[3] = 410U;
    assert(Mppt_ConvertAdc(raw, vdda, 400U, 400U, 1000U, 2000U,
                           &converted));
    assert(converted.inductor_ma > 45 && converted.inductor_ma < 55);
    raw[3] = 390U;
    assert(Mppt_ConvertAdc(raw, vdda, 400U, 400U, 1000U, 2000U,
                           &converted));
    assert(converted.inductor_ma < -45 && converted.inductor_ma > -55);
    raw[3] = 400U;
    raw[5] = 0U;
    assert(Mppt_ValidateAdc(raw, 1500U, 1000U, 2000U, &vdda) & MPPT_SENSOR_VREF);
    raw[5] = 1500U;
    raw[4] = 4095U;
    assert(Mppt_ValidateAdc(raw, 1500U, 1000U, 2000U, &vdda) & MPPT_SENSOR_NTC);
    raw[4] = 2048U;
    raw[3] = 4090U;
    assert(Mppt_ValidateAdc(raw, 1500U, 1000U, 2000U, &vdda) & MPPT_SENSOR_CURRENT);
    raw[3] = 400U;
    raw[0] = 5000U;
    assert(Mppt_ValidateAdc(raw, 1500U, 1000U, 2000U, &vdda) & MPPT_SENSOR_SATURATED);
    raw[0] = 1500U;
    assert(Mppt_ValidateAdc(raw, 1500U, 2000U, 1000U, &vdda) & MPPT_SENSOR_FACTORY);
    assert(Mppt_ValidateAdc(raw, 1500U, 1000U, 2000U, 0) & MPPT_SENSOR_FACTORY);
}

static void test_esp_link_frame(void)
{
    MpptEspSnapshot s = {0};
    char frame[160];
    size_t length;
    s.sequence = 7U;
    s.uptime_ms = 1000U;
    s.sample_ms = 950U;
    s.lv_mv = 12000U;
    s.hv_mv = 18000U;
    s.inductor_ma = -50;
    s.load_ma = 25;
    s.battery_temp_cC = 2400;
    s.sample_valid = 1U;
    length = MpptEsp_FormatFrame(&s, frame, sizeof(frame));
    assert(length > 0U && length == strlen(frame));
    assert(strcmp(frame,
        "MPPT1,M,7,1000,950,12000,18000,-50,25,2400,0,0*DF5B\r\n") == 0);
    assert(frame[length - 2U] == '\r' && frame[length - 1U] == '\n');
    assert(MpptEsp_FormatFrame(&s, frame, 12U) == 0U);
    s.uptime_ms = 1100U; /* Same ADC data is now stale. */
    length = MpptEsp_FormatFrame(&s, frame, sizeof(frame));
    assert(length > 0U && strcmp(frame, "MPPT1,I,7,1100,0,0*4E3E\r\n") == 0);
    assert(strstr(frame, "12000") == 0); /* Never publish stale values. */
    s.uptime_ms = 1000U;
    s.sample_valid = 0U;
    assert(MpptEsp_FormatFrame(&s, frame, sizeof(frame)) > 0U);
    assert(strncmp(frame, "MPPT1,I,", 8U) == 0);
}

static void test_esp_command_rejection(void)
{
    const char *line = "MPPT1,C,cmd-1,7,1000,CHARGE,1000*92DF\r\n";
    MpptEspCommand command = {0};
    char bad[80];
    char ack[160];
    size_t length;
    assert(MpptEsp_ParseCommand(line, strlen(line) - 1U, &command));
    assert(strcmp(command.id, "cmd-1") == 0);
    assert(command.frame_sequence == 7U && command.ttl_ms == 1000U);
    assert(command.charge && command.target_mw == 1000U);
    strcpy(bad, line);
    bad[20] = '9';
    assert(!MpptEsp_ParseCommand(bad, strlen(bad) - 1U, &command));
    assert(MpptEsp_RejectCommand(&command, 7U, 100U, 10U, 0U,
                                  1U, 0U, 0U) == MPPT_ESP_REJECT_LOCKED);
    assert(MpptEsp_RejectCommand(&command, 6U, 100U, 10U, 0U,
                                  1U, 0U, 0U) == MPPT_ESP_REJECT_STALE_FRAME);
    assert(MpptEsp_RejectCommand(&command, 7U, 100U, 1000U, 0U,
                                  1U, 0U, 0U) == MPPT_ESP_REJECT_EXPIRED);
    assert(MpptEsp_RejectCommand(&command, 7U, 100U, 10U, 0U,
                                  1U, 0U, 1U) == MPPT_ESP_REJECT_DUPLICATE);
    assert(MpptEsp_RejectCommand(&command, 7U, 100U, 10U, 1U,
                                  1U, 1U, 0U) == MPPT_ESP_REJECT_FAULT);
    assert(MpptEsp_RejectCommand(&command, 7U, 100U, 10U, 0U,
                                  1U, 1U, 0U) == MPPT_ESP_REJECT_UNSUPPORTED);
    length = MpptEsp_FormatAck(&command, MPPT_ESP_REJECT_LOCKED,
                               2000U, 65537U, 0U, ack, sizeof(ack));
    assert(length == strlen(ack) &&
           strstr(ack, "MPPT1,A,cmd-1,REJECTED,hardware_locked,2000,65537,0*") == ack);
    assert(MpptEsp_FormatAck(&command, MPPT_ESP_REJECT_LOCKED,
                             2000U, 65537U, 0U, ack, 16U) == 0U);
}

int main(void)
{
    test_profiles_and_lock();
    test_buck_and_faults();
    test_boost_and_auto();
    test_bad_samples_and_config();
    test_fault_matrix();
    test_power_loss_and_startup();
    test_load_and_rollover();
    test_storage_power_cut();
    test_protocol_safety();
    test_adc_validation();
    test_esp_link_frame();
    test_esp_command_rejection();
    puts("mppt_core: all tests passed");
    return 0;
}
