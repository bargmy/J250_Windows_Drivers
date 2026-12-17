# J250F Windows Phone 8.1 battery and clock

Requires the J250F CPU1 battery mailbox, the PM8937 RTC and the J250F
diagnostic page. Do not bind this driver to unrelated ACPI batteries.
The battery class receives its first tag after 60 seconds of Windows uptime
to avoid publishing during early phone power initialization. Until then,
the shell may show an empty battery. The driver only reads the fuel gauge
and charger data sampled by CPU1.

The optional `RtcOffset` DWORD under `Services\J250Battery` is the difference
in seconds between trusted UTC Unix time and the phone's raw `qpnp_rtc`
counter, sampled together. Calibrate per phone; do not copy this value from
another device. The tested board's counter was already above 1,400,000 s.
The driver ignores lower values, e.g. after a counter reset. Recheck the
counter and calibration after battery removal. With no calibration, the
clock path is disabled.

The driver applies the calibrated time at startup and retries if the WP
time service restores its pre-2020 fallback. Later valid time changes are
left alone for the session; they do not recalibrate the stored offset.
The PMIC time and alarm registers are never written.
