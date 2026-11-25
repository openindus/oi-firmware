.. _OI-Core:
.. _OI-CoreLite:

OI-Core & OI-CoreLite
=====================

Description
-----------

The OI-Core acts as the main module, directing all other modules by sending them commands. 
If your system has multiple modules, this is the one you need to program, and you don't have to worry about adding software to other modules.

The OI-Core module comes in two packages:

* OI-CoreLite: A simple but powerful control unit in a small BOI13 package.
* OI-Core: A more advanced version with Ethernet and, depending on the version, USB Host and 4G LTE features in BOI23 package.

.. _Core_versions_s:

The OI-Core is available in four versions:

.. list-table:: OI-Core versions
   :widths: 25 15 15 45
   :header-rows: 1
   :align: center

   * - Version
     - Ethernet
     - USB Host
     - 4G LTE modem
   * - OI-Core Ethernet
     - Yes
     - No
     - No
   * - OI-Core No 4G
     - Yes
     - Yes
     - No
   * - OI-Core Full
     - Yes
     - Yes
     - Yes, with a nano-SIM card holder
   * - OI-Core MFF2
     - Yes
     - Yes
     - Yes, with an eSIM (MFF2)

**Key Features:**

* Wired Connections: Facilitates communication with other equipment through RS232/RS485, CAN, or I2C interfaces.
* Wireless connectivity: Supports Bluetooth 5 and Wi-Fi 802.11 b/g/n
* Digital Inputs: Provides 4 digital input channels, facilitating the connection of external sensors, switches, or other digital devices.
* Digital Outputs: Features 4 channels for controlling external devices or actuators via digital signals.
* Analog Inputs: Additionally, the module includes 2 analog input channels, allowing for the processing of continuous voltage. 
  These analog inputs are not suitable for reading low-impedance sensors but are convenient for reading power supply voltage or conditioned analog signals.
* MicroSD card slot: Allows for convenient data storage.
* (OI-Core only) Network connectivity: Offers Ethernet capability.
* (OI-Core Full and MFF2 only) Cellular connectivity: Embeds a 4G LTE modem (Telit LE910Q1-WW) for internet access where no wired or Wi-Fi network is available.
* (OI-Core No 4G, Full and MFF2 only) USB Host interface: Useful for extending system capability; you can connect various equipment such as USB sticks, cameras, joysticks, mouses, and more.


Pinout
------

The pinout is common for OI-Core and OI-CoreLite and is as follow : 

.. image:: ../_static/mapping_core.png
    :width: 600
    :alt: OI-Core mapping
    :align: center

|

.. image:: ../_static/rendu_realiste_bornier.jpg
    :width: 400
    :alt: Terminal block pinout
    :align: center

|
| Digital inputs and outputs are mapped on the same physical pin.
| RS232 and RS485 are on the same pins. You can not use them all at once.
| **RS_TX** and **RS_RX** stand for RS232 configuration.
| **A** and **B** stand for RS485.

.. _Core_antennas_s:

Antennas
--------

The module has up to two antenna connectors:

* **Wi-Fi / Bluetooth antenna** (all versions, OI-CoreLite included): connector on the **front**, to the right of the terminal block when looking at the module from the front.
* **4G LTE antenna** (OI-Core Full and MFF2 only): connector on the **back**, on the opposite side.

Both connectors are **female SMA** connectors (Molex 73251-3460) at the edge of the board: screw on an antenna fitted with a **male SMA** connector, hand-tight.

.. image:: ../_static/core_antennas.png
    :width: 500
    :alt: Wi-Fi and 4G antenna connection
    :align: center

|

.. warning::
    The two connectors are identical, but the antennas are not: the Wi-Fi antenna is tuned for 2.4 GHz and the 4G antenna for the LTE bands.
    Swapping them still fits mechanically but severely reduces the range and may prevent the modem from registering on the network.

    Use **SMA** antennas, not **RP-SMA** (reverse polarity) ones, which are common for Wi-Fi: an RP-SMA antenna screws on but has no center pin, so it makes no contact.

.. note::
    Wi-Fi and 4G antennas can be supplied by OpenIndus on request.

Functions
---------

Below are the specifications for the OI-Core module. Click on the links in the function table to explore its I/O details, including access to code examples and programming APIs.

.. list-table:: OI-Core module hardware characteristics
   :widths: 55 45
   :align: center

   * - Power Supply Voltage
     - 9..30V DC
   * - **I/O**
     - 
   * - :ref:`Digital inputs (DIN) <din_s>`
     - 4
   * - :ref:`Digital output (DOUT) <dout_s>`
     - 4
   * - :ref:`Analog inputs 0-30V (AIN) <ain0-30_s>`
     - 2
   * - 5V Output (500mA)
     - 1
   * - **Field bus**
     - 
   * - :ref:`CAN (50kbps - 1 Mbps) <can_s>`
     - 1 
   * - :ref:`RS232/RS485 <rs232-485_s>`
     - 1 (Half-Duplex)
   * - **Interfaces**
     -
   * - :ref:`Wifi 802.11 b/g/n 2.4 GHz <wifi_s>`
     - 1
   * - :ref:`Bluetooth 5 <bluetooth_s>`
     - 1
   * - :ref:`I2C (5V Compatible) <i2cttl_s>`
     - 1
   * - :ref:`µSD Card Holder <sdcard_s>`
     - 1
   * - :ref:`USB Host 2.0 <usbhost_s>`
     - 1 (OI-Core No 4G, Full and MFF2 only)
   * - :ref:`Ethernet 10BaseT/100BaseTX <ethernet_s>`
     - 1 (OI-Core only)
   * - :ref:`4G LTE modem <modem_s>`
     - 1 (OI-Core Full and MFF2 only)
   * - **Others**
     -
   * - :ref:`RTC <rtc_s>`
     - 1
   * - CPU
     - ESP32-S3 (8MB)
   * - Programming interface
     - USB micro B
   * - Consumption (all outputs disabled)
     - < 1W
   * - Temperature range
     - -20 °C... +70°C
   * - Package OI-Core
     - :ref:`BOI23 <boi23_s>` 
   * - Package OI-CoreLite
     - :ref:`BOI13 <boi13_s>` 

.. _Core_pinout_s: