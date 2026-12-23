/* Goodix GT917D protocol, config, decoder, stale-state and HID tests. */
static jmp_buf gts_loop_done;
static unsigned gts_loop_step;

static void
gts_point(uint8_t *contacts, unsigned i, unsigned id, unsigned x, unsigned y)
{
	uint8_t *p = contacts + 8 * i;
	p[0] = (uint8_t)id;
	p[1] = (uint8_t)x;
	p[2] = (uint8_t)(x >> 8);
	p[3] = (uint8_t)y;
	p[4] = (uint8_t)(y >> 8);
	p[5] = p[6] = p[7] = 0;
}

static void
gts_loop_script(void)
{
	switch (++gts_loop_step) {
	case 1:
		assert(hid_count == 1); hid_event(0, 0, 1, 330, 1335);
		wire_gts_status(0x82);
		wire_gts_point(0, 0, 400, 1400);
		wire_gts_point(1, 1, 1079, 1326);
		break;
	case 2:
		assert(hid_count == 3);
		hid_event(1, 0, 1, 400, 1400);
		hid_event(2, 1, 1, 1079, 1326);
		/* Duplicate slot: whole frame is dropped, state moves nowhere. */
		wire_gts_status(0x82);
		wire_gts_point(0, 0, 800, 1800);
		wire_gts_point(1, 0, 400, 1400);
		break;
	case 3:
		assert(hid_count == 3);
		/* Explicit slot move: release slot 0, then press slot 1. */
		wire_gts_status(0x81);
		wire_gts_point(0, 1, 600, 1700);
		break;
	case 4:
		assert(hid_count == 5);
		hid_event(3, 0, 0, 400, 1400);
		hid_event(4, 1, 1, 600, 1700);
		/* Second-contact read NACKs; no publish, state stays held. */
		wire_gts_status(0x82);
		wire_gts_point(0, 0, 700, 1600);
		wire_gts_point(1, 1, 900, 1800);
		wire.nack_byte = wire.nbytes + 8;
		break;
	case 5:
		assert(hid_count == 5);
		assert(wire.gts_nacks == 1);
		/* Not-ready status is ignored and does not clear the register. */
		wire_gts_status(0x00);
		mock_time_ns += 200ull * NSEC_PER_MSEC;
		break;
	case 6:
		assert(hid_count == 6);
		hid_event(5, 1, 0, 600, 1700);
		assert(wire.gts_clears == 5); /* A..E, not the not-ready F */
		wire_gts_status(0x80);
		wire.nack_byte = 0;
		mock_time_ns += 301000ull * NSEC_PER_MSEC;
		break;
	case 7:
		assert(hid_count == 6);
		assert(wire.gts_clears == 6);
		assert(wire.sda && wire.scl && !wire.active);
		longjmp(gts_loop_done, 1);
	default: assert(false);
	}
}

static void
gts_clear_fail_script(void)
{
	switch (++gts_loop_step) {
	case 1:
		assert(hid_count == 1); hid_event(0, 0, 1, 330, 1335);
		/* Next frame is valid, but its 0x814e clear write will NACK. */
		wire_gts_status(0x81);
		wire_gts_point(0, 1, 640, 1500);
		wire.nack_byte = wire.nbytes + 8;
		break;
	case 2:
		assert(hid_count == 1); /* clear failed: valid frame not published */
		wire.nack_byte = 0;
		wire_gts_status(0x00);
		mock_time_ns += 200ull * NSEC_PER_MSEC;
		break;
	case 3:
		assert(hid_count == 2);
		hid_event(1, 0, 0, 330, 1335);
		longjmp(gts_loop_done, 1);
	default: assert(false);
	}
}

static void
gts_identity_loss_script(void)
{
	assert(++gts_loop_step == 1 && hid_count == 1);
	hid_event(0, 4, 1, 500, 1200);
	wire.gts_regs[0x140] = 'X';
	mock_time_ns += 30000ull * NSEC_PER_MSEC;
}

static void
test_gts_transport(void)
{
	uint8_t buf[GTS_READ_MAX], out[16];
	unsigned stage, got;

	fresh(); wire_gts_init();
	memset(buf, 0xee, sizeof(buf));
	assert(gts_gpio_read(GTS_REG_VERSION, buf, 8, &stage, &got) == 0);
	assert(stage == 8 && got == 8 && !memcmp(buf, "917D", 4));
	assert(buf[4] == 0x50 && buf[5] == 0x1c && buf[6] == 0 && buf[7] == 0);
	assert(wire.starts == 2 && wire.stops == 1);
	assert(wire.master_nacks == 1 && wire.master_acks == 7);
	assert(wire.nbytes == 4 && !memcmp(wire.bytes, "\xba\x81\x40\xbb", 4));
	assert(wire.sda && wire.scl && !wire.active);

	fresh(); wire_gts_init();
	static const uint8_t msg[3] = {1, 2, 3};
	assert(gts_gpio_write(GTS_REG_CONFIG + 0x20, msg, 3, &stage) == 0);
	assert(stage == 6);
	assert(wire.gts_write_calls == 1 && wire.gts_write_reg == GTS_REG_CONFIG + 0x20);
	assert(wire.gts_write_len == 3 && !memcmp(wire.gts_write_data, msg, 3));
	assert(wire.gts_regs[0x67] == 1 && wire.gts_regs[0x69] == 3);
	assert(wire.starts == 1 && wire.stops == 1 && wire.nbytes == 6);
	assert(!memcmp(wire.bytes, "\xba\x80\x67\x01\x02\x03", 6));

	/* Slave NACKs on address/register bytes, with bounded recovery. */
	for (unsigned nak = 1; nak <= 4; nak++) {
		fresh(); wire_gts_init();
		wire.nack_byte = nak;
		memset(buf, 0xee, sizeof(buf));
		stage = 0; got = 99;
		assert(gts_gpio_read(GTS_REG_VERSION, buf, 8, &stage, &got) == -2);
		assert(buf[0] == 0xee && got < 8 && stage != 0);
		assert(wire.sda && wire.scl && !wire.active);
	}
	fresh(); wire_gts_init();
	wire.nack_byte = 5; /* first payload byte of a write */
	memset(out, 0, sizeof(out));
	assert(gts_gpio_write(GTS_REG_CONFIG, msg, 3, &stage) == -2);
	assert(wire.gts_write_calls == 0);
	assert(wire.sda && wire.scl && !wire.active);

	/* Clock stretch timeout and stuck lines propagate errors and recover. */
	fresh(); wire_gts_init();
	wire.fail_clock = 5;
	wire.stretch = FTS_GPIO_STRETCH_US + 1;
	memset(buf, 0xee, sizeof(buf));
	assert(gts_gpio_read(GTS_REG_VERSION, buf, 8, &stage, &got) == -4);
	assert(buf[0] == 0xee && stage != 0);
	assert(wire.sda && wire.scl && !wire.active);
	fresh(); wire_gts_init();
	wire.stuck_sda = true;
	assert(gts_gpio_read(GTS_REG_VERSION, buf, 8, &stage, &got) == -6);
	assert(stage == 1 && wire.sda && wire.scl && !wire.active);
	fresh(); wire_gts_init();
	wire.stuck_scl = true;
	assert(gts_gpio_read(GTS_REG_VERSION, buf, 8, &stage, &got) == -4);
	assert(stage == 1 && wire.sda && wire.scl);
}

static void
test_gts_probe_config(void)
{
	uint8_t cfg[GTS_CONFIG_LEN], d[8] = {0};
	unsigned tries = 9;

	fresh(); wire_gts_init();
	gts_gpio_reset();
	assert(nsleeps == 4);
	assert(sleeps[0] == 20 && sleeps[1] == 2 && sleeps[2] == 6 && sleeps[3] == 50);
	assert((gpio[GPIO_IO(GPIO_RST) / 4] & 2u) != 0);
	assert((gpio[GPIO_CTL(GPIO_RST) / 4] & 0x200u) != 0);
	assert((gpio[GPIO_CTL(GPIO_ATTN) / 4] & 0x200u) == 0);
	assert((gpio[GPIO_CTL(GPIO_ATTN) / 4] & 3u) == 3);

	/* Identity is ID 0x917D + sensor 0; DT-vs-device cfg byte is log-only. */
	fresh(); wire_gts_init();
	assert(wire.gts_regs[0x047] == 0x41 && gts_config[0] == 0x52);
	assert(gts_gpio_identity());
	assert(wire.nbytes == 4 * 3 && wire.gts_write_calls == 0);
	fresh(); wire_gts_init();
	wire.gts_regs[0x140] = '8';
	assert(!gts_gpio_identity());
	fresh(); wire_gts_init();
	wire.gts_regs[0x14a] = 1;
	assert(!gts_gpio_identity());
	fresh(); wire_gts_init();
	wire.nack_byte = 1;
	assert(!gts_gpio_identity());
	assert(wire.nbytes == 1); /* stops before sensor/config-version reads */

	memcpy(cfg, gts_config, sizeof(cfg));
	assert(gts_cfg_validate(cfg, sizeof(cfg)) == 0);
	assert(gts_cfg_checksum(cfg, sizeof(cfg)) == 0xdf);
	assert(gts_cfg_validate(cfg, sizeof(cfg) - 1) == -20);
	assert(gts_cfg_validate(NULL, sizeof(cfg)) == -20);
	cfg[0] ^= 1;
	assert(gts_cfg_validate(cfg, sizeof(cfg)) == -21);
	memcpy(cfg, gts_config, sizeof(cfg));
	cfg[GTS_CONFIG_LEN - 1] = 0;
	assert(gts_cfg_validate(cfg, sizeof(cfg)) == -22);

	/* Successful 228-byte write to 0x8047. */
	fresh(); wire_gts_init();
	assert(gts_gpio_send_config(&tries) == 0 && tries == 1);
	assert(wire.gts_write_calls == 1 && wire.gts_write_reg == GTS_REG_CONFIG);
	assert(wire.gts_write_len == GTS_CONFIG_LEN);
	assert(!memcmp(wire.gts_write_data, gts_config, GTS_CONFIG_LEN));
	assert(!memcmp(&wire.gts_regs[0x047], gts_config, GTS_CONFIG_LEN));
	assert(wire.starts == 1 && wire.stops == 1);

	/* One transient NACK is retried; the second attempt transmits fully. */
	fresh(); wire_gts_init();
	wire.nack_byte = 4; /* first payload byte */
	assert(gts_gpio_send_config(&tries) == 0 && tries == 2);
	assert(nsleeps == 1 && sleeps[0] == 10);
	assert(wire.gts_write_calls == 1);
	assert(!memcmp(wire.gts_write_data, gts_config, GTS_CONFIG_LEN));
	assert(!memcmp(&wire.gts_regs[0x047], gts_config, GTS_CONFIG_LEN));

	/* A present-but-absent controller fails all three bounded attempts. */
	fresh(); wire_gts_init();
	wire.absent = true;
	assert(gts_gpio_send_config(&tries) == -2 && tries == 3);
	assert(wire.gts_write_calls == 0);
	assert(nsleeps == 2 && sleeps[0] == 10 && sleeps[1] == 10);
	assert(wire.sda && wire.scl && !wire.active);

	(void)d;
}

static void
test_gts_decode(void)
{
	uint8_t contacts[8 * GTS_MAX_CONTACTS];
	struct fts_hid_frame next, untouched;
	memset(&untouched, 0xa5, sizeof(untouched));

	memset(contacts, 0, sizeof(contacts));
	next = untouched;
	assert(gts_hid_decode(0x80, contacts, 0, &next) == 0 && next.active == 0);

	gts_point(contacts, 0, 7, 1080, 2280);
	next = untouched;
	assert(gts_hid_decode(0x81, contacts, 1, &next) == 0);
	assert(next.active == (1u << 7) && next.x[7] == 1080 && next.y[7] == 2280);

	memset(contacts, 0, sizeof(contacts));
	for (unsigned i = 0; i < 10; i++) {
		gts_point(contacts, i, 9 - i, i * 10, i * 20);
	}
	next = untouched;
	assert(gts_hid_decode(0x8a, contacts, 10, &next) == 0);
	assert(next.active == 0x3ff);
	for (unsigned i = 0; i < 10; i++) {
		unsigned slot = 9 - i;
		assert(next.x[slot] == (uint16_t)(i * 10));
		assert(next.y[slot] == (uint16_t)(i * 20));
	}

	/* Every rejected frame leaves the output frame untouched. */
	gts_point(contacts, 0, 0, 100, 200);
	for (unsigned fault = 0; fault < 11; fault++) {
		int expect = 0;
		unsigned count = 1;
		uint8_t status = 0x81;
		switch (fault) {
		case 0: status = 0x01; expect = 1; break; /* not ready */
		case 1: status = 0x91; expect = 1; break; /* reserved bit 4 */
		case 2: status = 0xc1; expect = 1; break; /* reserved bit 6 */
		case 3: status = 0x8f; count = 15; expect = 2; break;
		case 4: status = 0x82; expect = 2; break; /* count mismatch */
		case 5: gts_point(contacts, 0, 0x80, 100, 200); expect = 3; break;
		case 6: gts_point(contacts, 0, 10, 100, 200); expect = 3; break;
		case 7: gts_point(contacts, 0, 0x10, 100, 200); expect = 3; break;
		case 8:
			memset(contacts, 0, sizeof(contacts));
			gts_point(contacts, 0, 3, 100, 200);
			gts_point(contacts, 1, 3, 300, 400);
			status = 0x82; count = 2; expect = 4; break;
		case 9: gts_point(contacts, 0, 0, 1081, 200); expect = 5; break;
		default: gts_point(contacts, 0, 0, 100, 2281); expect = 5; break;
		}
		next = untouched;
		assert(gts_hid_decode(status, contacts, count, &next) == expect);
		assert(!memcmp(&next, &untouched, sizeof(next)));
		gts_point(contacts, 0, 0, 100, 200);
	}
	next = untouched;
	assert(gts_hid_decode(0x80, NULL, 0, &next) == 1);
	assert(!memcmp(&next, &untouched, sizeof(next)));
}

static void
test_gts_report_assembly(void)
{
	uint8_t status, contacts[8 * GTS_MAX_CONTACTS];
	unsigned count, stage;

	/* 0 contacts: one 10-byte read, no second read. */
	fresh(); wire_gts_init(); wire_gts_status(0x80);
	status = 0;
	assert(gts_gpio_report(&status, contacts, &count, &stage) == 0);
	assert(status == 0x80 && count == 0);
	for (unsigned i = 0; i < sizeof(contacts); i++) { assert(contacts[i] == 0); }
	assert(wire.starts == 2 && wire.stops == 1 && !wire.gts_nack);

	/* 1 contact: still one read; byte 9 is the key, not contact 1. */
	fresh(); wire_gts_init();
	wire_gts_status(0x81); wire_gts_point(0, 6, 321, 654);
	assert(gts_gpio_report(&status, contacts, &count, &stage) == 0);
	assert(status == 0x81 && count == 1);
	assert(contacts[0] == 6 && contacts[1] == (321 & 0xff) && contacts[2] == (321 >> 8));
	assert(contacts[3] == (654 & 0xff) && contacts[4] == (654 >> 8));
	assert(wire.starts == 2 && wire.stops == 1);

	/* 2 contacts: 8-byte second read at 0x8158, ID byte spans the split. */
	fresh(); wire_gts_init();
	wire_gts_status(0x82);
	wire_gts_point(0, 4, 400, 1400);
	wire_gts_point(1, 5, 1079, 1326);
	assert(gts_gpio_report(&status, contacts, &count, &stage) == 0);
	assert(status == 0x82 && count == 2);
	assert(contacts[0] == 4 && contacts[1] == (400 & 0xff) && contacts[2] == (400 >> 8));
	assert(contacts[3] == (1400 & 0xff) && contacts[4] == (1400 >> 8));
	assert(contacts[8] == 5 && contacts[9] == (1079 & 0xff) && contacts[10] == (1079 >> 8));
	assert(contacts[11] == (1326 & 0xff) && contacts[12] == (1326 >> 8));
	assert(wire.starts == 4 && wire.stops == 2);
	assert(wire.nbytes == 8);
	assert(!memcmp(wire.bytes, "\xba\x81\x4e\xbb", 4));
	assert(!memcmp(wire.bytes + 4, "\xba\x81\x58\xbb", 4));

	/* 10 contacts: 72-byte second read, inclusive bounds. */
	fresh(); wire_gts_init();
	wire_gts_status(0x8a);
	for (unsigned i = 0; i < 10; i++) {
		wire_gts_point(i, 9 - i, i == 9 ? 1080 : i * 100, i == 8 ? 2280 : i * 200);
	}
	assert(gts_gpio_report(&status, contacts, &count, &stage) == 0);
	assert(count == 10);
	for (unsigned i = 0; i < 10; i++) {
		unsigned slot = 9 - i;
		unsigned x = i == 9 ? 1080 : i * 100;
		unsigned y = i == 8 ? 2280 : i * 200;
		assert(contacts[8 * i] == slot);
		assert(contacts[8 * i + 1] == (x & 0xff));
		assert(contacts[8 * i + 2] == (x >> 8));
		assert(contacts[8 * i + 3] == (y & 0xff));
		assert(contacts[8 * i + 4] == (y >> 8));
	}
	assert(wire.starts == 4 && wire.stops == 2);

	/* Count 15 is rejected without issuing a second read. */
	fresh(); wire_gts_init(); wire_gts_status(0x8f);
	assert(gts_gpio_report(&status, contacts, &count, &stage) == 0);
	assert(status == 0x8f && count == 15 && wire.starts == 2 && wire.stops == 1);
	struct fts_hid_frame rejected;
	assert(gts_hid_decode(status, contacts, count, &rejected) == 2);

	/* Partial second-read failure keeps status ready for clearing/recovery. */
	fresh(); wire_gts_init();
	wire_gts_status(0x83);
	wire_gts_point(0, 0, 100, 200);
	wire_gts_point(1, 1, 300, 400);
	wire_gts_point(2, 2, 500, 600);
	wire.nack_byte = 8; /* read address of second transaction */
	assert(gts_gpio_report(&status, contacts, &count, &stage) == -2);
	assert(status == 0x83 && count == 3);
	assert(wire.gts_nack && wire.sda && wire.scl && !wire.active);
}

static void
test_gts_hid_loop(void)
{
	fresh(); wire_gts_init();
	power_ready = allow_hid = true; mock_tick_ns = 100;
	boot_hid = boot_daisy = boot_gpio = boot_power = boot_busywait = boot_goodix = 1;
	wire_gts_status(0x81); wire_gts_point(0, 0, 330, 1335);
	gts_loop_step = 0; hid_sleep_hook = gts_loop_script;
	vince_input_start();
	if (!setjmp(gts_loop_done)) { started_fn(NULL, 0); assert(false); }
	assert(gts_loop_step == 7 && hid_count == 6 && power_calls == 1);
	assert(!qup_maps && !qup_accesses);
	assert(wire.gts_write_calls >= 2);
	hid_sleep_hook = NULL;

	/* Valid frame + failed status clear: hold state, never publish. */
	fresh(); wire_gts_init();
	power_ready = allow_hid = true; mock_tick_ns = 100;
	boot_hid = boot_daisy = boot_gpio = boot_power = boot_busywait = boot_goodix = 1;
	wire_gts_status(0x81); wire_gts_point(0, 0, 330, 1335);
	gts_loop_step = 0; hid_sleep_hook = gts_clear_fail_script;
	vince_input_start();
	if (!setjmp(gts_loop_done)) { started_fn(NULL, 0); assert(false); }
	assert(gts_loop_step == 3 && hid_count == 2);
	assert(wire.gts_clears == 1);
	hid_sleep_hook = NULL;

	/* Optional probe repeats stop and release after identity loss. */
	fresh(); wire_gts_init();
	power_ready = allow_hid = true; mock_tick_ns = 100;
	boot_hid = boot_daisy = boot_gpio = boot_power = boot_busywait = boot_goodix = boot_probe = 1;
	wire_gts_status(0x81); wire_gts_point(0, 4, 500, 1200);
	gts_loop_step = 0; hid_sleep_hook = gts_identity_loss_script;
	vince_input_start(); started_fn(NULL, 0);
	assert(gts_loop_step == 1 && hid_count == 2);
	hid_event(1, 4, 0, 500, 1200);
	hid_sleep_hook = NULL;
}

static void
test_gts_gates(void)
{
	/* Invalid opt-ins never touch the bus and never map QUP. */
	for (unsigned fault = 0; fault < 4; fault++) {
		fresh(); wire_gts_init();
		boot_daisy = boot_goodix = 1;
		if (fault == 0) { boot_gpio = 1; boot_goodix = 2; }
		if (fault == 1) { /* goodix without gpio */ }
		if (fault == 2) { boot_gpio = 1; boot_reports = 1; }
		if (fault == 3) { boot_gpio = 1; boot_goodix = -1; }
		vince_input_start();
		if (starts) { started_fn(NULL, 0); }
		assert(!wire.nbytes && !qup_maps);
		assert(wire.sda && wire.scl);
	}

	/* Goodix hints without daisytouch=1 do not start a thread. */
	fresh(); wire_gts_init();
	boot_goodix = boot_gpio = 1;
	vince_input_start();
	assert(starts == 0 && !wire.nbytes && !qup_maps);

	/* HID requires the existing power + busywait flags. */
	for (unsigned fault = 0; fault < 2; fault++) {
		fresh(); wire_gts_init(); power_ready = true;
		boot_hid = boot_daisy = boot_gpio = boot_goodix = 1;
		if (!fault) { boot_power = 1; } /* busywait missing */
		else { boot_busywait = 1; } /* power missing */
		vince_input_start(); started_fn(NULL, 0);
		assert(!wire.nbytes && !hid_count && !qup_accesses);
		assert(!(gpio[GPIO_IO(GPIO_RST) / 4] & 2u));
	}

	/* Identity failure blocks config send and HID with the existing marker. */
	fresh(); wire_gts_init();
	power_ready = allow_hid = true; mock_tick_ns = 100;
	boot_hid = boot_daisy = boot_gpio = boot_power = boot_busywait = boot_goodix = 1;
	wire.gts_regs[0x140] = 'X';
	vince_input_start(); started_fn(NULL, 0);
	assert(!hid_count && wire.gts_write_calls == 0 && !wire.gts_nack);

	/* Probe-only path resets, checks identity, sends config, repeats summary. */
	fresh(); wire_gts_init();
	boot_daisy = boot_gpio = boot_goodix = boot_probe = 1;
	vince_input_start(); started_fn(NULL, 0);
	assert(wire.gts_write_calls == 1 && wire.gts_write_reg == GTS_REG_CONFIG);
	assert(wire.gts_write_len == GTS_CONFIG_LEN && !hid_count);
	assert(nsleeps == 6);
	assert(sleeps[0] == 20 && sleeps[1] == 2 && sleeps[2] == 6 && sleeps[3] == 50);
	assert(sleeps[4] == 30000 && sleeps[5] == 30000);
	assert(wire.sda && wire.scl);
}

static void
test_gpio_gts(void)
{
	test_gts_transport();
	test_gts_probe_config();
	test_gts_decode();
	test_gts_report_assembly();
	test_gts_hid_loop();
	test_gts_gates();
}
