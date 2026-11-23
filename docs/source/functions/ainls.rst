.. _ainls_s:

Analog Inputs Low Signal
========================

Description
-----------

This feature is present on all several modules:

* :ref:`OI-AnalogLS` (x10)

The Analog Input Low Signal (AINLS) functionality provides high-precision signal acquisition for various sensor types including thermocouples, 
RTDs (Resistance Temperature Detectors), and strain gauges. 
It delivers exceptional resolution for low-level signal detection and processing.

Key features:

* 16-bit resolution, corresponding to 76 μV (with gain = 1) or as low as 0.6 μV (with gain = 128)
* 10 analog inputs configurable as 5 differential analog input pairs
* Integrated current generator for exciting passive sensors like 2-wire, 3-wire or 4-wire RTDs
* Programmable Gain with settings from 1 to 128

For sensors like RTDs, a constant current source is necessary. To limit acquisition errors, the excitation current flows through a precision resistor, 
and the voltage across this resistor serves as the reference voltage for the digitization stage (ratiometric measurement).

When measuring differential pairs, the maximum voltage range is ±2.5V. Using the integrated programmable gain (with gains from 1 to 128), 
the maximum voltage range can be reduced to ±20mV. Using gain amplification for very low voltage signals increases precision while maintaining resolution.

Voltage Requirements:

* When gain is disabled: Each analog input must be between -50mV and 5.05V relative to ground
* When gain is 1 to 16: Input voltage range must be from (150mV + Vdiff,max * (Gain-1) / 2) to (4.85V – Vdiff,max * (Gain-1) / 2)
* When gain is 32 to 128: Input voltage range must be from (150mV + 15.5 * Vdiff,max) to (4.85V – 15.5 * Vdiff,max)

The Analog Input Low Signal functionality integrates a matrix that establishes connections in the excitation multiplexers and sensor terminal block. 
These connections are physically implemented on the board and cannot be controlled through software.

The matrix is optimized to allow simultaneous reading of:

* 5 thermocouples, or
* 5 RTDs with 2 wires, or
* 3 RTDs with 3 wires, or
* 2 RTDs with 4 wires, or
* 4 strain gauges excited by voltage, or
* 2 strain gauges excited by current

Reading different types of sensors simultaneously is possible if the sensor assignment on the terminal block is compatible with the existing matrix.

Connection example:
~~~~~~~~~~~~~~~~~~~

.. image:: ../_static/analogls_connection.png
    :width: 500
    :alt: Example of connection for an Analog Inputs Low Signal module
    :align: center

|

.. _ainls_rtd:

Connecting RTDs (PT100 / PT1000)
--------------------------------

An RTD is a temperature sensor made of a platinum resistor: 100 Ω at 0 °C for a PT100, 1000 Ω at 0 °C for a PT1000.
The module sends a small current through the RTD and measures the voltage across it to get its resistance, then the temperature.

An RTD has two ends and no polarity. It comes with 2, 3 or 4 wires: with 3 or 4 wires, one end or both ends have two wires,
which lets the module remove the resistance of the cable from the measurement.

.. _ainls_terminals:

Terminal names
~~~~~~~~~~~~~~

The terminals are printed EANA1+ to EANA5- on the module. In the code, they are called ``AIN_A_P`` to ``AIN_E_N``:

.. list-table::
   :widths: 35 30 35
   :header-rows: 1
   :align: center

   * - Printed on the module
     - Terminal number
     - Name in the code
   * - EANA1+
     - 12
     - ``AIN_A_P``
   * - EANA1-
     - 11
     - ``AIN_A_N``
   * - EANA2+
     - 10
     - ``AIN_B_P``
   * - EANA2-
     - 9
     - ``AIN_B_N``
   * - EANA3+
     - 8
     - ``AIN_C_P``
   * - EANA3-
     - 7
     - ``AIN_C_N``
   * - EANA4+
     - 6
     - ``AIN_D_P``
   * - EANA4-
     - 5
     - ``AIN_D_N``
   * - EANA5+
     - 4
     - ``AIN_E_P``
   * - EANA5-
     - 3
     - ``AIN_E_N``

Identify the wires of your RTD
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Before wiring, find which wires are on the same end of the RTD. Wires of the same colour are usually on the same end
(for example red on one end and white on the other), but this depends on the manufacturer, so check with an ohmmeter:

* between two wires of the same end: almost 0 Ω (only the cable),
* between the two ends: about 108 Ω for a PT100, or about 1080 Ω for a PT1000 (at 20 °C).

In the drawings below, the wires of one end are red and the wires of the other end are grey.

.. _ainls_rtd_choice:

Which wiring to choose
~~~~~~~~~~~~~~~~~~~~~~

Use the wiring that matches the number of wires of your RTD.

.. list-table::
   :widths: 28 24 24 24
   :header-rows: 1
   :align: center

   * -
     - 2 wires
     - 3 wires
     - 4 wires
   * - Cable resistance
     - Measured
     - Compensated
     - Not measured
   * - Accuracy
     - Short cables only
     - Good
     - Best
   * - Terminals per RTD
     - 2
     - 3
     - 4
   * - RTDs per module
     - Up to 5
     - Up to 3
     - Up to 2

.. note::
   With 2 wires, the module also measures the resistance of the cable, and reads it as a higher temperature.
   Each ohm of cable (both wires together) adds about 2.6 °C with a PT100, and about 0.26 °C with a PT1000.
   For example, 10 m of 0.22 mm² cable (about 1.6 Ω for the two wires) adds about 4 °C with a PT100, and 0.4 °C with a PT1000.
   With more than a few metres of cable, use a PT1000, or a 3-wire or 4-wire RTD.

In your program, declare each RTD with ``addSensor()``: give the type of sensor (``RTD_PT100`` or ``RTD_PT1000``) and the terminals
it is connected to, as shown for each wiring below. Then read the temperature with ``readTemperature()``:

.. code-block:: cpp

    #include "OpenIndus.h"
    #include "Arduino.h"

    AnalogLS analogls;

    void setup(void)
    {
        Serial.begin(115200);

        // First sensor added: analogls.sensors[0]
        analogls.addSensor(RTD_PT100, {AIN_A_P, AIN_A_N});
    }

    void loop(void)
    {
        float temperature = analogls.sensors[0]->readTemperature(); // in °C
        Serial.printf("Temperature: %.2f °C\n", temperature);
        delay(1000);
    }

RTD with 2 wires
~~~~~~~~~~~~~~~~

.. image:: ../_static/analogls_rtd_2_wires.png
    :width: 700
    :alt: Wiring of a 2-wire RTD on EANA1+ and EANA1-
    :align: center

|

* Connect one wire to EANA1+ (terminal 12) and the other wire to EANA1- (terminal 11). The two wires can be swapped.

.. code-block:: cpp

    analogls.addSensor(RTD_PT100, {AIN_A_P, AIN_A_N});

Up to 5 RTDs with 2 wires: connect the next ones the same way on EANA2 (``{AIN_B_P, AIN_B_N}``), EANA3 (``{AIN_C_P, AIN_C_N}``),
EANA4 (``{AIN_D_P, AIN_D_N}``) and EANA5 (``{AIN_E_P, AIN_E_N}``).

RTD with 3 wires
~~~~~~~~~~~~~~~~

A 3-wire RTD has one wire on one end, and two wires on the other end.

.. image:: ../_static/analogls_rtd_3_wires.png
    :width: 700
    :alt: Wiring of a 3-wire RTD on EANA1+, EANA1- and EANA2-
    :align: center

|

* Connect the single wire to EANA1+ (terminal 12).
* Connect the two wires of the other end to EANA1- (terminal 11) and EANA2- (terminal 9). These two wires can be swapped.

.. code-block:: cpp

    analogls.addSensor(RTD_PT100, {AIN_A_P, AIN_A_N, AIN_B_N});

The module also measures the resistance of one wire of the cable, and removes the cable from the result.
This works if the 3 wires have the same length and section, which is the case with a standard 3-wire cable.

Up to 3 RTDs with 3 wires:

.. list-table::
   :widths: 10 25 35 30
   :header-rows: 1
   :align: center

   * - RTD
     - Single wire
     - Two wires of the other end
     - Code
   * - 1
     - EANA1+ (12)
     - EANA1- (11) and EANA2- (9)
     - ``{AIN_A_P, AIN_A_N, AIN_B_N}``
   * - 2
     - EANA2+ (10)
     - EANA3+ (8) and EANA3- (7)
     - ``{AIN_B_P, AIN_C_P, AIN_C_N}``
   * - 3
     - EANA4+ (6)
     - EANA4- (5) and EANA5- (3)
     - ``{AIN_D_P, AIN_D_N, AIN_E_N}``

RTD with 4 wires
~~~~~~~~~~~~~~~~

A 4-wire RTD has two wires on each end.

.. image:: ../_static/analogls_rtd_4_wires.png
    :width: 700
    :alt: Wiring of a 4-wire RTD on EANA1+, EANA1-, EANA2+ and EANA2-
    :align: center

|

* Connect the two wires of one end to EANA1+ (terminal 12) and EANA1- (terminal 11).
* Connect the two wires of the other end to EANA2+ (terminal 10) and EANA2- (terminal 9).

The two wires of the same end can be swapped, and the two ends can be swapped.

.. code-block:: cpp

    analogls.addSensor(RTD_PT100, {AIN_A_P, AIN_A_N, AIN_B_P, AIN_B_N});

The current flows through one wire of each end, and the voltage is measured on the two other wires, where no current flows:
the resistance of the cable is not measured at all. This is the most accurate wiring, even with long cables.

Up to 2 RTDs with 4 wires: connect the second one the same way on EANA3 and EANA4 (``{AIN_C_P, AIN_C_N, AIN_D_P, AIN_D_N}``).
EANA5 stays free, for example for a thermocouple or a 2-wire RTD.

Using other terminals
~~~~~~~~~~~~~~~~~~~~~

The wirings above are the simplest, but other terminals can be used, for example to mix RTDs, thermocouples and strain gauges
on the same module. Give the terminals to ``addSensor()`` in this order:

* 2 wires: ``{EXC+, EXC-}``
* 3 wires: ``{EXC+, SENSE, EXC-}``
* 4 wires: ``{EXC+, SENSE+, SENSE-, EXC-}``

And follow these rules:

* EXC+ must be a ``+`` terminal (``AIN_x_P``), and EXC- must be a ``-`` terminal (``AIN_x_N``).
* EXC+ and SENSE+ are on one end of the RTD. SENSE (3 wires) or SENSE- (4 wires) and EXC- are on the other end.
* The SENSE wires can be on any free terminal, ``+`` or ``-``.
* A terminal can only be used by one sensor.

Troubleshooting
~~~~~~~~~~~~~~~

``readTemperature()`` returns ``nan``
    * A wire is not connected, or is not on the terminals given to ``addSensor()``.
    * With 3 or 4 wires, two wires of the same end are on EXC+ and EXC-: check the ends with an ohmmeter.
    * A PT1000 is declared as ``RTD_PT100``.
    * The temperature is out of range: -200 °C to +850 °C for a PT100, -200 °C to +525 °C for a PT1000.

The temperature is very low (below -150 °C)
    A PT100 is declared as ``RTD_PT1000``.

The console shows ``is not a positive AIn`` or ``is not a negative AIn``
    EXC+ is on a ``-`` terminal, or EXC- is on a ``+`` terminal: check the order of the terminals in ``addSensor()``.

The temperature is a few degrees too high (2 wires)
    The resistance of the cable is measured too, see :ref:`ainls_rtd_choice`.

The temperature is a few degrees wrong (3 wires)
    The 3 wires do not have the same length or section.

Characteristics
---------------

.. list-table:: Analog inputs LS specifications
   :widths: 33 33 33
   :header-rows: 1
   :align: center

   * - Characteristic
     - Value
     - Remark
   * - Resolution
     - 16-bit
     -
   * - Input voltage range
     - ±2.5V (differential)
     -
   * - Gain range
     - 1 to 128
     -
   * - Sampling rate
     - Up to 4kSPS
     -
   * - Supported sensors
     - Thermocouples, RTDs (2-wire, 3-wire and 4-wire), Strain gauges
     -
   * - Number of channels
     - 5 differential channels
     -

Code examples
-------------

Example: Reading RTD, Thermocouple and Strain Gauge Simultaneously
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. literalinclude:: ../../examples/AINSensor.cpp
    :language: cpp

Example 1: Reading a PT1000 RTD sensor
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. literalinclude:: ../../examples/RTD.cpp
    :language: cpp

Example 2: Reading a Type K Thermocouple
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. literalinclude:: ../../examples/Thermocouple.cpp
    :language: cpp

Example 3: Reading a Strain Gauge
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. literalinclude:: ../../examples/StrainGauge.cpp
    :language: cpp

Software API
------------

AnalogInputsLS Class
~~~~~~~~~~~~~~~~~~~~

.. doxygenclass:: AnalogInputsLS
   :members:

RTD Class
~~~~~~~~~

.. doxygenclass:: RTD
   :members:

Raw Sensor Class
~~~~~~~~~~~~~~~~

.. doxygenclass:: RawSensor
  :members:

Thermocouple Class
~~~~~~~~~~~~~~~~~~

.. doxygenclass:: Thermocouple
   :members:

Strain gauge Class
~~~~~~~~~~~~~~~~~~

.. doxygenclass:: StrainGauge
   :members:

Available Sensor Types
~~~~~~~~~~~~~~~~~~~~~~

.. list-table:: Supported Sensor Types
   :widths: 30 70
   :header-rows: 1
   :align: center

   * - Sensor Type
     - Description
   * - RTD_PT100
     - Platinum RTD with 100Ω resistance at 0°C
   * - RTD_PT1000
     - Platinum RTD with 1000Ω resistance at 0°C
   * - THERMOCOUPLE_B
     - Type B thermocouple (250°C to 1820°C)
   * - THERMOCOUPLE_E
     - Type E thermocouple (-200°C to 1000°C)
   * - THERMOCOUPLE_J
     - Type J thermocouple (-210°C to 1200°C)
   * - THERMOCOUPLE_K
     - Type K thermocouple (-270°C to 1372°C)
   * - THERMOCOUPLE_N
     - Type N thermocouple (-200°C to 1200°C)
   * - THERMOCOUPLE_R
     - Type R thermocouple (-50°C to 1768°C)
   * - THERMOCOUPLE_S
     - Type S thermocouple (-50°C to 1768°C)
   * - THERMOCOUPLE_T
     - Type T thermocouple (-200°C to 400°C)
   * - STRAIN_GAUGE
     - Strain gauge sensor