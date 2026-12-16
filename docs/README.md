<div align="center">

<img src="art/mibdash.svg" width="100%" alt="Audi MIBDash · CREC — MIB2 High, ESP32-C3 and OBD-II">

**Телеметрия на штатной приборке Audi A6 / A7 C7.5**

<a href="../CHANGELOG.md"><img src="art/mmi.svg" alt="MMI patch 1.5.4"></a> <a href="../firmware/audi_crec_esp32c3/"><img src="art/esp.svg" alt="ESP32 firmware 1.3.8"></a> <a href="../LICENSE.md"><img src="art/terms.svg" alt="Separate component licenses"></a>

[English](../README.md) · [Сборка](build.md) · [Совместимость](compatibility.md) · [Протокол](protocol.md)

<img src="screens/sport.png" width="480" alt="SPORT · коррекция зажигания, наддув и лямбда">

</div>

Кадр симулятора 1.5.4 с условными значениями. [Анимация предыдущей версии 1.5.3](screens/tour.gif). Штатную рамку NAV рисует сама приборка.

Телеметрия двигателя, трансмиссии и пневмоподвески на штатной цветной приборке Audi A6 / A7 C7.5. Экраны открываются во вкладке NAV и переключаются левым роликом руля. После настройки телефон для сбора данных не нужен.

[История версий](../CHANGELOG.md) · [Планы](../ROADMAP.md) · [Bluetooth](bluetooth.md)

## Экраны

| Экран | Что показывает |
| --- | --- |
| [START](screens/start.png) | Прогрев четырёх узлов и общую шкалу WARMUP под ними |
| [HIGHWAY](screens/highway.png) | Текущий и средний расход, ресивер, компрессор пневмы, напряжение и четыре температуры |
| [SPORT](screens/sport.png) | Коррекция зажигания, наддув и лямбда. Внизу впуск, масло, ОЖ и коробка |
| [TEMPS](screens/engine.png) | Слева масло двигателя и ОЖ, справа масло коробки (ATF) и блок управления (TCU). Внизу оба ряда впуска, изменение ATF за минуту и максимум двух датчиков спортдифференциала |
| [STAGE 2](screens/air.png) | Давление топлива, коррекции зажигания по шести цилиндрам, коробка, расход и напряжение |

## Подключение

```mermaid
flowchart LR
    ECU["Блоки авто"] <-->|OBD| OBD["vLinker MC+"]
    OBD <-->|BLE| ESP["ESP32-C3"]
    ESP -->|Wi-Fi · UDP| MMI["MIBDash"]
    MMI -.->|Экран| ESP
    MMI -->|NAV| FIS(["Приборка"])
    classDef vehicle fill:#202631,stroke:#738197,color:#f2f5fa
    classDef bridge fill:#102e40,stroke:#55bef8,color:#d6f1ff,stroke-width:2px
    classDef display fill:#32171e,stroke:#f54a55,color:#fff0f1,stroke-width:2px
    class ECU,OBD vehicle
    class ESP bridge
    class MMI,FIS display
```

Адаптер vLinker MC+ подключается к OBD. ESP32-C3 получает ответы по BLE и отправляет их по Wi-Fi на MIB2 High. Приложение сообщает плате, какой экран открыт. На SPORT плата дополнительно запрашивает лямбду. Обороты остаются для определения работы двигателя и предупреждений. На START чаще опрашиваются коробка и спортдифференциал.

Целевые 3 Гц на SPORT зависят от времени ответа адаптера и других блоков. Экраны дополняют штатные показания. Пороги прогрева настроены в проекте, их нельзя считать заводскими рекомендациями.

## Проверка без автомобиля

Из корня проекта запусти `./tools/check.sh`. Нужны Bash, компилятор C++17, Node.js 18+ и Python 3.10+. Команда проверяет протокол, веб-интерфейс ESP и обработку отчётов.

В репозитории есть исходники ESP32-C3 1.3.8 и патч MIBDash 1.5.4. Для сборки Java выполни `./tools/build-mmi.sh` в чистой копии с JDK 17. Для ESP используй [инструкцию по сборке](build.md#esp32-c3-bridge). Готового установщика для MMI, заводских образов и модификаций CarPlay в комплекте нет.

## Условия использования

Прошивку ESP32-C3 можно бесплатно использовать и дорабатывать для некоммерческих целей в рамках [PolyForm Noncommercial 1.0.0](../firmware/LICENSE.md). При распространении приложи текст лицензии или ссылку на неё и сохрани [строку с указанием проекта](../firmware/NOTICE). Для коммерческого использования нужно отдельное письменное разрешение. Оплату или долю можно согласовать в договоре. [Как связаться и на что распространяются условия](../LICENSE.md).

Патч основан на [L0r3kp/MIBDash](https://github.com/L0r3kp/MIBDash) и распространяется по [GPLv3](../patches/LICENSE). Перед отправкой отчёта прочитай [правила обезличивания](../CONTRIBUTING.md).
