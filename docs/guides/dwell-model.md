# The passenger dwell model

This page explains how long a train stands at a stop where passengers board and alight. It gives the formula that a run uses, the assumptions behind it, the default coefficients and where they come from, a worked example, and how to change the model. Read it when you want to understand or calibrate the dwell times of a case.

## What the model is for

A timetable gives each stop a planned dwell. Passengers who board and alight can need more time than that, and more so on a crowded platform or a crowded train. The passenger-dependent dwell model estimates that time from the number of passengers at each door of the train, so that a busy stop makes the train stand longer and the delay carries on along its route.

The model is the dwell-time model of Gibson, Baeza and Willumsen (1989) for buses at congested stops, as used by Fernandez, Burgos and Cortes (2007) in their microscopic model of bus stops:

- Gibson, J., Baeza, I. and Willumsen, L. (1989). Bus-stops, congestion and congested bus-stops. *Traffic Engineering and Control*, 30(6). <https://trid.trb.org/view/296139>
- Fernandez, R., Burgos, V. and Cortes, C. (2007). *Results of the microscopic modelling of traffic interactions at stops, junctions and roads for the design of bus rapid transit facilities.*

In the original model every passenger has coefficients of its own. EGTRAIN takes the same coefficients for every passenger, so the terms of a door add up to its number of boarding and alighting passengers.

## How the dwell of a stop is decided

When a train comes to a stand at a stop, it stands for the longest of:

- the planned dwell of the stop: **Minimum dwell (s)** on the tab **Timetable** of the dock **Services** (`dwell_seconds`);
- the minimum dwell of the station, when it has one and the service is not one of its exceptions ([station minimum dwell](#station-minimum-dwell));
- the passenger dwell of this page, when passengers board or alight there.

It does not leave before the planned departure of the stop, when the stop has one. The run counts in steps of one second, so a dwell of 20.5 s keeps the train 20 s. Where nobody boards or alights, the passenger dwell is 0 and the stop lasts its planned dwell, also in a case without passengers. Passengers can make a stop longer than planned, never shorter. [Dwell control](#dwell-control-and-the-platform-capacity-limit) can shorten or extend the passenger dwell.

Other rules can keep the train after its dwell is over without changing the dwell: a red signal, a hold for a [transfer connection](editing-a-case.md#transfer-connections) and the turnaround of a [rolling stock connection](editing-a-case.md#rolling-stock-connections).

Without dwell control the run computes the passenger dwell once, in the first second of the stop, from the passengers who alight and board in that second. Passengers who reach the platform later still board while the train stands, but do not make the stop longer.

## The formula

For each car i of the train and each of its two doors j, with B boarding and A alighting passengers at that door:

```text
A_speedup = min(A, 1 / beta6) when beta6 > 0, otherwise A

door(i, j) = B * (beta2 + beta3 * delta1 + beta4 * delta2(i))
           + A * (beta5 * exp(-beta6 * A_speedup) + beta7 * delta3)

dwell = beta0 + beta1 * delta1 + the largest door(i, j) of the train
```

| Term | Field in **Passengers > Dwell Time Model** | What it adds |
| --- | --- | --- |
| beta0 | **Min dwell time to open and close doors** (β0) | seconds that every stop with passengers takes |
| beta1 | **Extra time on a crowded platform** (β1) | seconds added once when the platform is crowded |
| beta2 | **Time per boarding passenger** (β2) | seconds per passenger who boards at the door |
| beta3 | **Extra time per boarding passenger, crowded platform** (β3) | seconds added per boarding passenger when the platform is crowded |
| beta4 | **Extra time per boarding passenger, crowded car** (β4) | seconds added per boarding passenger when the car is crowded |
| beta5 | **Time per alighting passenger** (β5) | seconds per alighting passenger, before the speed-up |
| beta6 | **Alighting speed-up per passenger at a door** (β6) | how fast the time per alighting passenger falls, down to beta5 / e when beta6 is positive |
| beta7 | **Extra time per alighting passenger, crowded train** (β7) | seconds added per alighting passenger when the train is crowded |

The busiest door decides the dwell: the doors work at the same time, and the train leaves when the slowest one is done.

EGTRAIN limits the speed-up of the source model at A = 1 / beta6 when beta6 is positive. Beyond that count, each additional alighting passenger takes beta5 / e seconds, so the total alighting time keeps growing. With the defaults, the limit is about 11.6 passengers per door and the minimum time per passenger is about 0.740 s: 20 passengers take 14.8 s and 50 take 37.0 s, before any crowding term. With beta6 = 0 the term is A * beta5; for a negative beta6 it keeps the exponential formula without a limit.

The three crowding flags are 1 when their value is above the threshold, and 0 otherwise:

| Flag | Crowded when | Threshold field (key) | Default |
| --- | --- | --- | --- |
| delta1, platform | the passengers on the platform, divided by its capacity, are above the share | **Platform crowded above (share of capacity)** (`passenger_platform_crowding_threshold`) | 0.65 |
| delta2(i), car | more passengers than the number board car i | **Threshold no. boarding passengers per car triggering a crowded car boarding** (`passenger_car_boarding_threshold`) | 15 |
| delta3, train | the passengers on board, divided by the capacity of the train, are above the share | **Max allowed onboard occupancy rate (for passenger comfort)** (`passenger_onboard_crowding_threshold`) | 0.7 |

The platform count is the passengers who waited on the platform before the train let anyone off, for any train, plus those who alight. Passengers held at the station entrance do not count. The capacity of a platform comes from its length and width; a platform of the default 100 m by 2.5 m holds 99 passengers. The train count is its load after the stop: the passengers who stay on board plus those who board. The same on-board threshold decides when a train is crowded for the **On-board crowding weight** of the route choice model.

## Assumptions in the code

- **Cars and doors.** A train has one car for its traction unit and one for each whole wagon of its composition, the sum of `number_of_wagons` of its units. Every car has two doors, the traction unit too.
- **Spread over the cars.** The boarding passengers are split equally over the cars, and so are the alighting passengers; the remainder goes to the last car.
- **Spread over the doors.** Within a car, the first door gets a random number of the passengers of that car, drawn from a normal distribution with a mean of half of them and a standard deviation of 20 % of that mean; the second door gets the rest. The draws use the random seed of the run, so the same case and seed give the same dwells ([random seed](command-line.md#random-seed)). A draw below 0 counts as 0.
- **Capacity of a train.** A train carries the sum of the **Passenger capacity** of its units when every unit sets one, and otherwise 300 passengers per car.
- **One train load.** The run does not know the load of each car, so delta3 uses the load of the whole train for every car.

## Default coefficients

A case that sets no coefficients uses a calibration on the metro of Santiago de Chile, with the thresholds 0.65, 15 and 0.7:

| beta0 | beta1 | beta2 | beta3 | beta4 | beta5 | beta6 | beta7 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 5.631 | 0.000 | 0.815 | 0.564 | 0.016 | 2.012 | 0.086 | 0.562 |

These values are a starting point. For a study of a real line, calibrate the coefficients on dwell times measured there.

Earlier releases used other defaults, based on the calibration of the legacy Paimpol case, and added the crowding terms beta3, beta4 and beta7 once per door instead of per passenger:

| Release | beta0 to beta7 | Crowding terms |
| --- | --- | --- |
| 1.1.2 and earlier | 7, 0.32, 18.23, 0.564, 4.838, 22.24, 0.04, 0.562 | once per door |
| 1.2.0 | 7, 0.32, 1.823, 0.564, 4.838, 2.224, 0.04, 0.562 | once per door |
| 1.3.0 | 5.631, 0, 0.815, 0.564, 0.016, 2.012, 0.086, 0.562 | per passenger |

In 1.2.0 beta2 and beta5 were the whole-door times of the Paimpol calibration divided by its 10 boarding and 10 alighting passengers per door. The passenger dwell of a 2-car train with the passengers spread evenly over its doors, on an uncrowded platform and train:

| Boarding / alighting | 1.2.0 | 1.3.0 | Current |
| --- | --- | --- | --- |
| 20 / 0 | 16.1 s | 9.7 s | 9.7 s |
| 40 / 20 | 39.2 s | 20.5 s | 20.5 s |
| 100 / 100 | 77.9 s | 32.3 s | 44.9 s |
| 200 / 200 | 118.0 s | 48.5 s | 84.2 s |
| 0 / 300 | 15.3 s | 5.9 s | 61.1 s |

The current model uses the 1.3.0 coefficients and crowding terms, with the alighting speed-up limit described above. A case that sets its own coefficients keeps them and uses the same limit when beta6 is positive.

## Worked example

A train of two cars (one wagon) without a passenger capacity carries 600 passengers. It arrives with 100 on board at a stop with a planned dwell of 30 s and no planned departure. The platform is 100 m by 2.5 m, so it holds 99 passengers. 40 passengers wait there for this train, nobody waits for another one, and 20 passengers alight. The case uses the defaults.

1. **Crowding.** The platform holds 40 + 20 = 60 passengers, 0.61 of its capacity, which is not above 0.65: delta1 = 0. The train leaves with 100 - 20 + 40 = 120 on board, 0.2 of its capacity: delta3 = 0. Each car has 40 / 2 = 20 boarding passengers, more than 15: delta2 = 1 for both cars.
2. **Doors.** Each car has 20 boarding and 10 alighting passengers. Take a draw that splits them evenly: each door has 10 boarding and 5 alighting passengers.
3. **Boarding time of a door.** 10 × (0.815 + 0.564 × 0 + 0.016 × 1) = 10 × 0.831 = 8.31 s.
4. **Alighting time of a door.** 5 × (2.012 × exp(-0.086 × 5) + 0.562 × 0) = 5 × 2.012 × 0.6505 = 6.54 s.
5. **Busiest door.** 8.31 + 6.54 = 14.85 s, the same at every door.
6. **Passenger dwell.** 5.631 + 0 × 0 + 14.85 = 20.49 s.
7. **Dwell of the stop.** 20.49 s is less than the planned 30 s, so the train stands 30 s.

The draw is random, so the doors rarely get exactly half. If a draw puts 12 of the 20 boarding passengers of a car at one door, that door takes 12 × 0.831 + 6.54 = 16.52 s and the passenger dwell is 22.15 s, still below 30 s.

At a busier stop, with 200 passengers waiting for the train and the rest the same, the platform holds 220 passengers, 2.2 times its capacity: delta1 = 1. Each door has 50 boarding passengers at 0.815 + 0.564 + 0.016 = 1.395 s each, 69.75 s, plus the same 6.54 s of alighting. The train leaves with 280 on board, 0.47 of its capacity, so delta3 stays 0. The passenger dwell is 5.631 + 0 + 76.29 = 81.93 s, longer than the planned dwell, and the train stands 81 s.

## Dwell control and the platform capacity limit

Dwell control (the group **Dwell time control** of the dock **Traffic Management**, `dwell_control`) works with the passenger dwell instead of replacing it. When a train comes to a stand, dwell control computes the passenger dwell at once, from the passengers who alight and those who wait on the platform for the train and fit on board, and makes it the dwell of the stop when it is longer. It then:

- holds a train that would leave too soon after the train ahead on its route, for at most **Maximum hold (s)** after that dwell;
- shortens the dwell of a train that arrived more than **Late threshold (s)** late, down to **Minimum dwell (s)** of the group or the planned dwell of the stop, whichever is longer, but never below the minimum dwell of the station. The passengers who cannot board in the shorter time at their door, by the boarding time per passenger of the formula, are left behind and plan again.

The lists **Services** and **Stations** of the group limit dwell control to some trains and stations. A stop that they leave out keeps the passenger dwell. The rules are under [simulation settings](scene-schema.md#simulation-settings) in the scene schema.

The platform capacity limit, **No** for **Join the waiting queue even on a full platform** on the tab **General** of the dock **Passengers**, keeps passengers off a full platform at the station entrance. They are not on the platform, so they do not count for delta1 and do not board until they are let in. A full train takes no more passengers, so the passengers it leaves behind add no boarding time.

## Station minimum dwell

A station can require a longer stop, for example for a crew change: **Minimum dwell (s)** in the table of stations of the dock **Infrastructure** (`minimum_dwell_seconds` in `stations.json`). Every call at the station then lasts at least that long, except for the services under **Dwell exceptions**. It raises the planned dwell of the stop; the passenger dwell is compared with the higher value. A train that passes the station without stopping is not affected, and the planned times are not moved: validation warns when a planned stop is shorter than the minimum, because the train then leaves late. The [editing guide](editing-a-case.md#infrastructure) describes the columns, and [`stations.json`](scene-schema.md#stationsjson) the keys.

## Changing the coefficients

Open **Editors > Passengers** and choose the tab **Dwell Time Model**. Its group **Dwell time model** starts with a line on the model, then has the eight coefficient fields (0 to 1,000,000 each; each label ends with its beta, such as **Time per boarding passenger** (β2)) and the three thresholds: **Platform crowded above (share of capacity)** and **Max allowed onboard occupancy rate (for passenger comfort)** take 0 to 1, and **Threshold no. boarding passengers per car triggering a crowded car boarding** a whole number of 0 or more. A case that sets none of them shows the defaults. An edit writes the coefficients or the threshold to the case, also when the value equals the default, and **Restore defaults** gives every field its default again and removes the keys from the case. Each change is one step of **Edit > Undo** and applies from the next run.

![The dock Passengers of Paimpol on its tab Dwell Time Model, beside General, Passengers, Demand and Route Choice Model. The group Dwell time model starts with the line Parameters of Gibson's model for the interaction between boarding and alighting passengers and the dwell of trains at stations. The defaults are shown: Min dwell time to open and close doors (β0) 5.631, Extra time on a crowded platform (β1) 0, Time per boarding passenger (β2) 0.815, Extra time per boarding passenger, crowded platform (β3) 0.564, Extra time per boarding passenger, crowded car (β4) 0.016, Time per alighting passenger (β5) 2.012, Alighting speed-up per passenger at a door (β6) 0.086, Extra time per alighting passenger, crowded train (β7) 0.562, Platform crowded above (share of capacity) 0.65, Max allowed onboard occupancy rate (for passenger comfort) 0.7 and Threshold no. boarding passengers per car triggering a crowded car boarding 15, with the button Restore defaults at the bottom of the group.](../images/editing-a-case-dwell-model.png)

In `scene.json` the coefficients and thresholds are four optional keys of `simulation_settings`:

```json
{
  "simulation_settings": {
    "passenger_dwell_coefficients": [5.631, 0.0, 0.815, 0.564, 0.016, 2.012, 0.086, 0.562],
    "passenger_platform_crowding_threshold": 0.65,
    "passenger_onboard_crowding_threshold": 0.7,
    "passenger_car_boarding_threshold": 15
  }
}
```

This shows only the dwell keys; `scene.json` has other keys too.

`passenger_dwell_coefficients` needs exactly eight numbers, beta0 to beta7. Their ranges and error codes are in [simulation settings](scene-schema.md#simulation-settings). The legacy export writes the keys to `EGTRAINInitialParameters.json` with a warning, because the original program uses its built-in values.

## Known limitations

- **The same coefficients everywhere.** The coefficients and thresholds apply to every stop, station and train of the case. Door width, step height, platform height and the type of rolling stock do not enter the model.
- **Two doors per car.** Every car has two doors, whatever the rolling stock has.
- **One load for the whole train.** delta3 uses the load of the whole train for every car, and delta2 compares the boarding passengers of a car, not of a door, with its threshold.
- **Passengers counted once.** Without dwell control the dwell is set in the first second of the stop. Passengers who reach the platform later board without making the stop longer.
