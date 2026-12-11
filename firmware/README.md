# Project Mu support for physical keys and the battery

`j250f-keys-and-battery.patch` targets `bargmy/kernel_samsung_msm8917_UEFI` at commit `a220a94`. It adds the button state interface used by Samsung Physical Keys and an ACPI control-method battery for Windows RT 8.1.

The battery implementation uses Windows' built-in driver. Project Mu reads state of charge, voltage, and current from the SM5703 fuel gauge and reports USB power status from the charger. It uses the stock pack design capacity of 2600 mAh at 3.85 V and does not change charger settings.

The ACPI tables and CPU1 monitor compiled. Live readings, battery change notifications, and a complete firmware build remain to be verified.
