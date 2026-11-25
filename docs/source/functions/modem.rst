.. _modem_s:

4G LTE modem
============

Description
-----------

The **OI-Core Full** and **OI-Core MFF2** versions of the :ref:`OI-Core<OI-Core>` embed a
**Telit LE910Q1-WW** 4G LTE modem (see :ref:`OI-Core versions<Core_versions_s>`). It is connected
to the ESP32-S3 over its native USB port (GPIO19 = D-, GPIO20 = D+) and powered on/off by the
ESP32-S3 through a dedicated control line (GPIO21).

The modem provides an IP connection to the internet. It is exposed as a standard network
interface (PPP ``esp_netif``), so any library based on the ESP-IDF network stack (HTTP client,
MQTT, sockets, :ref:`Cloud<cloud_s>`...) can use it, just like :ref:`Ethernet<ethernet_s>` or
:ref:`Wi-Fi<wifi_s>`.

.. note::
    The modem is not available on OI-CoreLite, OI-Core Ethernet and OI-Core No 4G. The firmware
    does not tell the versions apart: on a module without modem, ``begin()`` succeeds but the
    status stays ``NO_MODEM``.

Before using the modem:

* **OI-Core Full**: insert a nano-SIM card in the SIM card holder,
* **OI-Core MFF2**: the SIM is an eSIM (MFF2) soldered on the board, there is no card to insert,
* in both cases, the SIM subscription must include **data**,
* connect the 4G antenna (see :ref:`Antennas<Core_antennas_s>`).

Connection sequence
-------------------

The whole connection is handled by a background task, so your application code never blocks:

#. :cpp:func:`Modem::begin` installs the USB Host, creates the PPP network interface and starts
   the connection task. The modem is powered on only if it is not already detected on USB, and
   the radio stays off until ``start()``.
#. :cpp:func:`Modem::start` turns the radio on. The task then:

   * checks the SIM card (and enters the PIN code if the SIM asks for it),
   * waits for the registration on the mobile network (home or roaming),
   * opens the data connection (PPP) and obtains an IP address.

#. :cpp:func:`Modem::waitConnected` waits until the IP address is obtained.
   :cpp:func:`Modem::isConnected` and :cpp:func:`Modem::getStatus` can also be polled from
   ``loop()``.

Once connected, the task watches the link and reconnects by itself:

* **Connection lost**: a new attempt is made after 5 s.
* **Failed attempt** (no registration within 120 s, data connection refused, or no IP address
  within 60 s): the radio is turned off for 30 s, then the delay is doubled at each new failure,
  up to 15 min. This avoids hammering the network, which some operators penalize. The delay is
  reset by a successful connection, ``setApn()``, ``setPin()`` or ``stop()``.
* **Modem not answering**: after 30 failed AT commands in a row, the modem is power cycled.
* **Modem not detected on USB** 30 s after power-on: the power-on is retried (check the power
  supply).

:cpp:func:`Modem::stop` closes the data connection and turns the radio off, the modem stays
powered. :cpp:func:`Modem::end` also stops the task, uninstalls the USB Host and frees the
resources; ``begin()`` can be called again afterwards.

APN
---

The APN (Access Point Name) identifies the data network of your SIM provider.

* **Automatic** (default): ``begin()`` without argument. The network provides the default APN of
  the subscription. This works with most SIM cards.
* **Explicit**: if the data connection is refused (log ``Data connection refused ... (wrong APN or
  no data subscription?)``), give the APN of your SIM provider: ``begin("iot.1nce.net")``, or
  :cpp:func:`Modem::setApn` at any time. A new APN is applied at once if the modem is started.

SIM PIN code
------------

If the SIM card is protected by a PIN code, call :cpp:func:`Modem::setPin` before or after
``begin()``. The PIN is only used if the SIM asks for it.

.. warning::
    A refused PIN is **never retried** automatically, since the SIM card is blocked after 3 wrong
    PIN codes: call ``setPin()`` again with the right one. A blocked SIM card
    (``SIM_PUK_REQUIRED``) must be unlocked with its PUK code, in a phone.

Status
------

:cpp:func:`Modem::getStatus` returns the current step of the connection, and
:cpp:func:`Modem::statusToString` gives it as a readable string. Every error is also logged with
its cause.

.. list-table::
   :widths: 25 75
   :header-rows: 1
   :align: center

   * - Status
     - Meaning
   * - ``OFF``
     - Not started: ``begin()``/``start()`` not called, or ``stop()``
   * - ``NO_MODEM``
     - Modem not detected on USB (power supply?)
   * - ``SIM_NOT_INSERTED``
     - No SIM card detected. A SIM inserted afterwards is detected automatically
   * - ``SIM_PIN_REQUIRED``
     - The SIM needs a PIN code: call ``setPin()``
   * - ``SIM_PIN_WRONG``
     - The PIN code given by ``setPin()`` was refused. Not retried until a new ``setPin()``
   * - ``SIM_PUK_REQUIRED``
     - SIM blocked after too many wrong PIN codes: unlock it with its PUK code, in a phone
   * - ``SIM_ERROR``
     - Other SIM error (see logs)
   * - ``SEARCHING``
     - SIM ready, searching for a network
   * - ``DENIED``
     - Network found but registration denied by the operator (the cause is logged)
   * - ``NOT_REGISTERED``
     - No registration within the timeout (coverage? antenna?), retried
   * - ``REGISTERED``
     - Registered on the network, opening the data connection
   * - ``CONNECTED``
     - Data connection up, IP address obtained

Signal quality
--------------

:cpp:func:`Modem::getRssi` returns the signal level in dBm. It is read just before opening the
data connection: no AT command can be sent while the data connection is open, so the value stays
fixed for the whole session.

Using the connection
--------------------

When the modem is the only connected interface, it is the default route: any network library
uses it directly.

If :ref:`Ethernet<ethernet_s>` or :ref:`Wi-Fi<wifi_s>` is also connected, it takes priority as
the default route. To force a connection through the modem, bind it to the modem interface,
whose handle is given by :cpp:func:`Modem::getNetif`. The example below does it for an HTTP
request with the ``if_name`` field of ``esp_http_client``.

Debug
-----

To log the AT commands sent to the modem and its responses, set the log level of the ``Modem``
tag to debug:

.. code-block:: cpp

    esp_log_level_set("Modem", ESP_LOG_DEBUG);

Code examples
-------------

The example below connects to the 4G network, prints the signal level and sends an HTTP GET
request through the modem interface:

.. literalinclude:: ../../examples/Modem.cpp
    :language: cpp

To connect a module to the OpenIndus cloud over 4G, see the :ref:`Cloud<cloud_s>` example.

Software API
------------

.. doxygenclass:: Modem
    :members:

.. doxygenenum:: ModemStatus
