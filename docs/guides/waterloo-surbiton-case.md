# Waterloo to Surbiton

The bundled case `Waterloo_Surbiton` runs the same eight trains under four signalling systems: ETCS Level 2, ETCS Level 3, and virtual coupling with a constant and with a dynamic safety margin. It shows how closely trains follow each other under each of them. The line and the trains follow the case study of Quaglietta et al. (2022).

## The line and the trains

The case holds the 19.2 km from London Waterloo to Surbiton, in the direction away from London, and the two kilometres after it. All trains share one track as far as Berrylands Junction, at 18.16 km. There the line splits into two tracks, each with its own platforms at Surbiton.

Every station after Waterloo has a front and a rear platform on each track, 250 m apart, so that two trains can stand there one behind the other.

Two convoys of four trains leave Waterloo. Within a convoy the departures are 50 s apart.

| Train | Convoy without stops, from 07:05 | Convoy with stops, from 07:35 | Platform | Surbiton |
| --- | --- | --- | --- | --- |
| First, Class 455 | `F1-BR455` | `S1-BR455` | front | track A |
| Second, Class 450 | `F2-BR450` | `S2-BR450` | rear | track A |
| Third, Class 220 | `F3-BR220` | `S3-BR220` | front | track B |
| Fourth, Class 450 | `F4-BR450` | `S4-BR450` | rear | track B |

The second convoy stops at Clapham Junction, Wimbledon and Raynes Park for 30 s. The first train of each convoy runs its first 4.7 km at 65 km/h at most, a breakdown incident with a reduced speed, so that the others close up behind it.

## The scenarios

| Scenario | Signalling level | Safety margin |
| --- | --- | --- |
| ETCS Level 2 | that of the case, level 2 | none |
| ETCS Level 3, moving block | level 3 | constant, 50 m |
| Virtual coupling, constant margin | level 4 | constant, 50 m |
| Virtual coupling, dynamic margin | level 4 | dynamic, 50 m and the risk factors |

The scenarios differ in nothing else. **Editors > Scenarios** has these choices on the tab **Scenario**, in the fields **Signalling level** and **Safety margin**, where **As in the case** means level 2 and the constant margin. See [Signalling of a scenario](scenarios.md#signalling-of-a-scenario).

## Run the scenarios

1. Click **Open Case** in the toolbar, select `Waterloo_Surbiton` under **Bundled cases** and click **Open**.
2. Choose **Editors > Scenarios** and select a scenario.
3. Click **Run**, and **Run simulation**.
4. When the run has ended, open **Timetable** and, from Level 3 on, **Train separation** with **Open result view...** in the dock **Run Results**.
5. Select the next scenario and run it in the same way. A change of scenario removes the results, so export what you want to compare first. **Set delay baseline** stays disabled in this case, because the slow start of the first trains is an incident. Compare the arrivals in **Timetable** instead.

What to look at:

- **The network view in the replay.** Zoom in on Clapham Junction and move the slider of the **Replay** row to 07:41:25. From Level 3 on, the first two trains of the second convoy stand there together, one behind the other. At Level 2 the second train has not arrived yet. The last two trains stand there together at 07:42:50, and at Level 2 more than a minute later.
- **The signals.** At Level 2 the block sections begin at marker boards. At Level 3 and with virtual coupling there are none.
- **Train separation**, from Level 3 on. The distance from a train to the rear of the train ahead, with the margin that it has to keep. With the dynamic margin, **Parts of the margin** shows what each risk factor adds.
- **Timetable.** The planned times are the same in every scenario: those of the run with the constant margin, rounded down to 10 s. An arrival delay is therefore what another system needs more, plus up to 10 s from the rounding.

## What the runs give

| | Level 2 | Level 3 | Dynamic margin | Constant margin |
| --- | ---: | ---: | ---: | ---: |
| Convoy without stops: from the head of the first to the head of the fourth train at a steady speed | 3485 m | 1765 m | 1327 m | 746 m |
| Convoy without stops: headways at Berrylands Junction | 46, 48, 48 s | 26, 24, 24 s | 20, 20, 18 s | 11, 17, 11 s |
| Convoy without stops: from the first to the last arrival at Surbiton | 134 s | 66 s | 50 s | 33 s |
| Convoy with stops: from the first to the last arrival at Surbiton | 169 s | 78 s | 72 s | 55 s |

At Level 2 a train waits for whole block sections, so the distance changes from section to section, between 3.4 and 3.8 km. At Level 3 each train keeps its braking distance and the margin behind the train ahead. With virtual coupling it keeps the margin, and the distance by which it brakes less well than the train ahead.

With the constant margin the convoy is 58 % shorter than at Level 3, and with the dynamic margin 25 %. The paper has 59 % and 34 %, but its trains keep more than the constant margin at Level 3: the thesis counts the errors in their positions and the delays there too. The dynamic margin at Level 3 counts the position errors and the control delay. With it the convoy of this case is 1985 m long, and virtual coupling makes it 62 % shorter with the constant margin and 33 % shorter with the dynamic one. To run Level 3 with that margin, choose **Dynamic (risk factors)** under **Safety margin** in the scenario `ETCS Level 3, moving block`.

The distances of the paper are longer: 2515 m at Level 3, 1044 m with the constant and 1671 m with the dynamic margin. For the first two, one reason is that the thesis adds the position errors and the delays to the constant margin. The paper also names neither its block sections nor its line speeds, and gives the gradients only in a drawing, so this case cannot repeat its distances.

With stops, virtual coupling gains less over Level 3 than without them. The first two trains can enter a station together because they use different platforms, and so can the last two, but the third train still waits until the first two have left.

## Sources and assumptions

From the paper and the thesis behind it:

- mass, length, traction curve, braking rate and top speed of the trains, their order and the departures 50 s apart
- the slow start of the first train, over 4.70 km at 65 km/h
- the stops of the second convoy, and the junction at Berrylands, read from a drawing
- the thresholds for coupling, 100 m and 1 m/s, the constant margin of 50 m, and a delay of 1 s in the communication and in the control of a train

From other sources:

- the distances of the stations from Waterloo, from the Wikipedia articles on the stations
- the line speed of 60 mph to Clapham Junction, 40 mph through it and 75 mph to Wimbledon, from the [SimSig manual for Waterloo](https://www.simsig.co.uk/Wiki/Show?page=simulations:waterloo)

Assumed:

- block sections of 250 to 800 m, with a border between the front and the rear platform of a station
- level track. The paper calls the line hilly after Clapham Junction, but its gradients cannot be read from the drawing
- 75 mph from Wimbledon on, and 40 mph over the junction
- no lower speed in the station throat of Waterloo, for which the SimSig manual gives 15 mph
- 30 s at each stop, and the place of the second convoy half an hour after the first
- one signalling system on the whole line. The line itself has colour light signals

Do not read the results as the capacity of the South West Main Line. The case has one direction, two convoys and no other traffic.

[Data of the bundled cases](case-data.md) gives the references and the terms.
