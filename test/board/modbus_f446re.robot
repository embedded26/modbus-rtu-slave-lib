*** Settings ***
Documentation     The STM32F446 example on an emulated Nucleo-F446RE. Every request is sent with the timing of a
...               real line: 11 bits at 19200 baud are 573 us for each byte. Times are in emulated seconds.
Library           ${CURDIR}/frames.py
Test Setup        Start
Test Timeout      2 minutes

*** Variables ***
${ELF}            ${CURDIR}/../../build-make/modbus_f446re.elf
${LINE}           ${EMPTY}
${LED}            sysbus.gpioPortA.led
${DRIVER}         sysbus.gpioPortA.driver
${BUTTON}         sysbus.gpioPortC.button

*** Keywords ***
Start
    Reset Emulation
    Execute Command    $elf=@${ELF}
    Execute Command    include @${CURDIR}/modbus_f446re.resc
    Create Log Tester    0
    Create Terminal Tester    sysbus.usart1    timeout=0.1    defaultPauseEmulation=true    binaryMode=true
    Execute Command    emulation RunFor "0.01"

Send Bytes
    [Arguments]    @{bytes}
    FOR    ${byte}    IN    @{bytes}
        Execute Command    emulation RunFor "0.000573"
        Execute Command    sysbus.usart1 WriteChar ${byte}
    END

Send
    [Arguments]    ${request}
    @{bytes}=    Frame    ${request}
    Send Bytes    @{bytes}

Answer Should Be
    [Arguments]    ${answer}
    ${text}=    Frame Text    ${answer}
    Wait For Bytes On Uart    ${text}
    Should Not Be In Log    driver is off
    Should Not Be In Log    non existing peripheral

There Should Be No Answer
    Should Not Be On Uart    .    timeout=0.05    treatAsRegex=true
    Execute Command    pause

Pin Should Be
    [Arguments]    ${pin}    ${level}
    ${state}=    Execute Command    ${pin} State
    Should Be Equal    ${state.strip()}    ${level}

*** Test Cases ***
Registers Are Read And Written
    Send    01 03 00 00 00 02
    Answer Should Be    01 03 04 00 DC 00 28
    Send    01 10 00 00 00 02 04 00 96 00 3C
    Answer Should Be    01 10 00 00 00 02
    Send    01 03 00 00 00 02
    Answer Should Be    01 03 04 00 96 00 3C

Masked Write And Combined Read And Write
    # 0x00DC with AND 0x00F0 and OR 0x0005 is 0x00D5
    Send    01 16 00 00 00 F0 00 05
    Answer Should Be    01 16 00 00 00 F0 00 05
    # The write comes first, so the answer has the new second register
    Send    01 17 00 00 00 02 00 01 00 01 02 00 3C
    Answer Should Be    01 17 04 00 D5 00 3C

Refused Values And Addresses Get An Exception
    # 50.1 C is above the limit
    Send    01 06 00 00 01 F5
    Answer Should Be    01 86 03
    Send    01 03 27 0F 00 01
    Answer Should Be    01 83 02
    Send    01 2B 00 00
    Answer Should Be    01 AB 01

Coil Switches The LED
    Pin Should Be    ${LED}    False
    Send    01 05 00 00 FF 00
    Answer Should Be    01 05 00 00 FF 00
    Pin Should Be    ${LED}    True
    Send    01 05 00 00 00 00
    Answer Should Be    01 05 00 00 00 00
    Pin Should Be    ${LED}    False

Button Is A Discrete Input
    Send    01 02 00 00 00 01
    Answer Should Be    01 02 01 00
    Execute Command    ${BUTTON} Press
    Send    01 02 00 00 00 01
    Answer Should Be    01 02 01 01

Driver Is On Only During An Answer
    Pin Should Be    ${DRIVER}    False
    Create Terminal Tester    sysbus.usart1    timeout=0.1    defaultPauseEmulation=true    binaryMode=true
    Send    01 03 00 00 00 01
    Pin Should Be    ${DRIVER}    False
    Execute Command    emulation RunFor "0.05"
    Pin Should Be    ${DRIVER}    False
    Should Not Be In Log    driver is off

Broadcast Is Applied Without An Answer
    Send    00 06 00 00 00 64
    There Should Be No Answer
    Send    01 03 00 00 00 01
    Answer Should Be    01 03 02 00 64

Other Devices And Damaged Frames Get No Answer
    Send    02 03 00 00 00 01
    There Should Be No Answer
    Send Bytes    0x01    0x03    0x00    0x00    0x00    0x01    0x84    0x0B
    There Should Be No Answer
    Send    01 03 00 00 00 01
    Answer Should Be    01 03 02 00 DC

Answer Comes After The Silence And Not Before
    # 3.5 characters are 2.005 ms at 19200 baud. The emulator moves time in steps, so the upper limit is wider.
    Send    01 03 00 00 00 01
    Execute Command    emulation RunFor "0.0018"
    Answers Should Be    0
    Execute Command    emulation RunFor "0.0012"
    Answers Should Be    1

A Pause Shorter Than The Silence Keeps The Frame Together
    @{bytes}=    Frame    01 03 00 00 00 01
    Send Bytes    @{bytes[:4]}
    Execute Command    emulation RunFor "0.001"
    Send Bytes    @{bytes[4:]}
    Answer Should Be    01 03 02 00 DC

A Longer Pause Splits The Frame
    @{bytes}=    Frame    01 03 00 00 00 01
    Send Bytes    @{bytes[:4]}
    Execute Command    emulation RunFor "0.0022"
    Send Bytes    @{bytes[4:]}
    There Should Be No Answer
    Send    01 03 00 00 00 01
    Answer Should Be    01 03 02 00 DC

Longest Request And Too Long Frame
    # 256 bytes is the most that a frame may have, and the rest is noise
    @{bytes}=    Evaluate    [0x55] * 300
    Send Bytes    @{bytes}
    There Should Be No Answer
    Send    01 03 00 00 00 01
    Answer Should Be    01 03 02 00 DC

Reset In The Middle Of A Request Leaves The Bus Free
    Send    01 06 00 00 00 64
    Answer Should Be    01 06 00 00 00 64
    @{bytes}=    Frame    01 03 00 00 00 01
    Send Bytes    @{bytes[:4]}
    Execute Command    machine Reset
    # Renode forgets where the program starts
    Execute Command    sysbus LoadELF $elf
    Execute Command    emulation RunFor "0.01"
    Pin Should Be    ${DRIVER}    False
    # The rest of the request that the master still sends means nothing to the device
    Send Bytes    @{bytes[4:]}
    There Should Be No Answer
    Send    01 03 00 00 00 01
    Answer Should Be    01 03 02 00 DC

Counter Runs In Seconds
    Execute Command    emulation RunFor "2.5"
    Send    01 04 00 00 00 01
    Answer Should Be    01 04 02 00 02

*** Keywords ***
Answers Should Be
    [Documentation]    The device counts its own answers in input register 1, at input_storage + 2
    [Arguments]    ${count}
    ${address}=    Execute Command    sysbus GetSymbolAddress "input_storage"
    ${answers}=    Execute Command    sysbus ReadWord ${{int($address.strip(), 0) + 2}}
    Should Be Equal As Integers    ${answers}    ${count}
