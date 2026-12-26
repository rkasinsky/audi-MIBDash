# Телеметрия Audi · проекты и практики

[Обзор](README.md) · [Протокол](protocol.md) · [План измерений DL501](dl501-session-plan.md)

Обзор на 18 декабря 2026 года. Для A6/A7 C7.5 полезно разделить три задачи. Штатное окно NAV обслуживает MMI. ESP отвечает за опрос и потерю связи. Привязка каналов к физическим величинам зависит от конкретного блока автомобиля. Успешный запуск на другой машине подтверждает только часть этой цепочки.

## Штатная приборка

| Проект | Что можно проверить по исходникам | Где заканчивается применимость |
|---|---|---|
| [L0r3kp/MIBDash](https://github.com/L0r3kp/MIBDash) | Исходное приложение MMI под GPLv3, управление роликом, отрисовка и приём данных. Есть [отдельный приёмник журнала ESP](https://github.com/L0r3kp/MIBDash/blob/ae48d86153704f53910bdff5484cee1267a16699/mmi/src/local/mibdash/EspLog.java). | Автор указывает K3663 и K3663_1. Модуль OBD предлагается отдельно. Исходников его прошивки в проверенном дереве нет. |
| [MacsInSpace/mib-cluster-map](https://github.com/MacsInSpace/mib-cluster-map) · GPLv3 | [Передача окна приборки между приложениями](https://github.com/MacsInSpace/mib-cluster-map/blob/main/docs/Development.md#yield-file) через файл запроса с ограниченным сроком действия. | Механизм описан для Android Auto. Совместное использование окна при CarPlay требует отдельного теста. |
| [Toprr / VehLog](https://github.com/Toprr/audi-a6-a7-c7-mib2-high-diy-info-database-carplay-cockpit-overlay-vehicle-data-3d-car-model-kzb-mods/blob/main/docs/11-vehicle-data-logger.md) · GPLv3 | Автор проверил на A6 C7.5 передачу скорости, среднего расхода, дистанции, остановки и заднего хода из интерфейса MMI. | Испытана одна K3663_1. У автора не было валидных оборотов, температур масла и ОЖ, номера передачи. |
| [ekuka86/audi-mhi2-carplay-hud](https://github.com/ekuka86/audi-mhi2-carplay-hud) · GPLv3 | Штатные стрелки поворотов из CarPlay на A6 C7.5 с K3663. | Требует совместимости конкретного выпуска MMI. |
| [anugrahaawasthi/mhi2-carplay-gauge-maps](https://github.com/anugrahaawasthi/mhi2-carplay-gauge-maps) · GPLv3 | Автор проверил повороты Apple Maps и Google Maps на американской A7 с K3341. | На момент обзора полная карта и масштабирование отмечены как экспериментальные. Работа Яндекс Навигатора на P3634 не подтверждена. |
| [OneB1t/VcMOSTRenderMqb](https://github.com/OneB1t/VcMOSTRenderMqb) · Unlicense | Вывод собственной графики и VNC в Virtual Cockpit по MOST. | Проект для MQB, отдельная архитектура вывода. |

### Как проверить расход

В [каталоге измерений Toprr](https://github.com/Toprr/audi-a6-a7-c7-mib2-high-diy-info-database-carplay-cockpit-overlay-vehicle-data-3d-car-model-kzb-mods/blob/main/docs/12-vehicle-data-catalog.md) средний расход с запуска обновлялся через `updateBCShortTermAverageConsumption1`. Для проверки мгновенного расхода есть два кандидата с разным качеством подтверждения.

- У `updateBCCurrentConsumption1` в той записи одно невалидное обновление.
- `updateBCStatisticsTimeCurrentPeriodAC1` обновлялся часто, но его физический смысл и масштаб остались неизвестны.

На другой MMI сначала установить, появляются ли валидные обновления. Сравнить время и единицы со штатным борткомпьютером и каналом двигателя `204C`. Разобрать отдельно стоянку, ровное движение, изменение нагрузки и накат. Не подменять среднее по поездке долгосрочным средним. Совпадение имени метода не подтверждает наличие показаний.

## ESP, опрос и запись поездки

| Проект | Что взять за пример |
|---|---|
| [excieve/odographe](https://github.com/excieve/odographe) · MIT | Реальный vLinker MC+ по BLE, ESP32-C6 и Peugeot 408. [Пауза перед завершением поездки](https://github.com/excieve/odographe/blob/main/obd-trip/src/state_machine.rs), [отдельный интервал сохранения](https://github.com/excieve/odographe/blob/main/obd-trip/src/sampler.rs), [записи с длиной и CRC](https://github.com/excieve/odographe/blob/main/obd-store/src/log.rs) и восстановление после потери питания. Автор рекомендует от 8 МБ flash. Для C3 с 4 МБ потребуется собственный бюджет памяти. |
| [JMuffin/OBD2bridge](https://github.com/JMuffin/OBD2bridge) · GPLv3 | ESP32-S3, BLE, веб-настройка и редкий опрос медленных каналов. Для интерфейса приборки полезно дополнительно проверять возраст показаний по времени, поскольку длительность цикла меняется. |
| [cheeseprince/obd-gauge-cluster](https://github.com/cheeseprince/obd-gauge-cluster/blob/main/docs/AUDI-STATUS.md) · MIT | Для Q5 автор отдельно фиксирует факт ответа, гипотезу о формуле и проверку на холодной машине. Предупреждения по неподтверждённым шкалам отложены. |
| [pashokitsme/vagcan](https://github.com/pashokitsme/vagcan) · PolyForm Noncommercial | [Планировщик UDS](https://github.com/pashokitsme/vagcan/blob/master/crates/uds/vag-uds-client/src/schedule/mod.rs) различает временный сбой и отказ блока принять группу. [Виртуальный автомобиль](https://github.com/pashokitsme/vagcan/blob/master/docs/virtual-car.md) воспроизводит ошибки без машины. Автор проверял Octavia III FL с прямым CAN. |
| [ObdMetrics](https://github.com/tzebrowski/ObdMetrics) и [ObdGraphs](https://github.com/tzebrowski/ObdGraphs) · Apache-2.0 | Приоритетные запросы, объединение совместимых PID, журнал и повторный анализ. Размер пакета для Mode 01 не переносится автоматически на UDS. |
| [AndrOBD](https://github.com/fr3ts0n/AndrOBD/wiki/Data-item-update-time) · GPLv3 | Адаптация ожидания ответа для ELM. Полезно измерять длительность ответа и паузу после него отдельно. |
| [OpenDIAG](https://github.com/maximus64/opendiag-firmware) и [WiCAN](https://github.com/meatpiHQ/wican-fw) · GPLv3 | Варианты прямого CAN для будущего прототипа. Нужна проверка энергопотребления и отдельная интеграция с протоколом MIBDash. |

### Как отличить передачу от программы D/S/M

В [исследовании vagcan для DQ200](https://github.com/pashokitsme/vagcan/blob/master/research/.archive/car/gearbox-state.md) автор сверял код передачи с отношением скоростей валов. Положение селектора он проверял отдельно. Подтвердить D/S/M по этой записи не удалось. На низкой частоте также трудно различить запрошенную и уже включённую ступень.

Для DL501 нужны повторные метки P/N/D и D/S/M, независимая индикация ступени и отдельные измерения в установившемся движении. При нулевой выходной скорости отношение валов не вычисляется. Не переносить коды DQ200. [OBDb для A6](https://github.com/OBDb/Audi-A6/tree/main/tests/test_cases/2018/commands) даёт примеры ответов для проверки парсера. Версии трансмиссий могут отличаться.

[Ross-Tech](https://www.ross-tech.com/vcds/tour/adv-meas-blocks.php) описывает компромисс между числом каналов и частотой замеров. На стоянке сначала проверить каждый канал, затем небольшой пакет в одном блоке. Сравнить число валидных ответов, медиану, 95-й процентиль и самый долгий перерыв. Единичный таймаут не повод навсегда отключать групповой опрос.

## Что попробовать на действующем оборудовании

1. **Проверить источники данных.** Начать с температур и режимов [по плану DL501](dl501-session-plan.md). При проверке MMI сравнить средний расход и показание остановки с данными ESP.
2. **Проверить выгрузку короткой истории.** В [скрипте MIBDash](https://github.com/L0r3kp/MIBDash/blob/ae48d86153704f53910bdff5484cee1267a16699/installer/mibdash.sh#L436-L451) команда Save logs запрашивает журнал ESP и копирует его на SD. В 1.3.14 [отправитель](protocol.md#save-logs) проверен с Java на компьютере. На машине проверить доступность порта, полноту файла и задержки при выгрузке. При выключении питания буфер RAM пропадает.
3. **Только после испытаний решать вопрос постоянной записи.** Измерить свободную память с BLE и Wi-Fi, поведение при отключении питания и долю потерянных замеров. Проверить, достаточно ли ручной выгрузки, прежде чем добавлять накопитель.

## Условия использования

В таблицах указаны лицензии проверенных репозиториев. [Определение OSI](https://opensource.org/osd) требует возможности использования в том числе в коммерческих целях. У [vagcan](https://github.com/pashokitsme/vagcan/blob/master/LICENSE) и [прошивки ESP этого проекта](../firmware/LICENSE.md) исходники доступны с ограничением на коммерческое использование. На часть MMI распространяется [отдельная GPLv3](../LICENSE.md). Данные [OBDb](https://github.com/OBDb/Audi-A6) отмечены CC BY-SA 4.0. Обзор не включает сторонний код или наборы данных.
