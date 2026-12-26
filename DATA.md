# Data of the bundled cases

The bundled cases in `EGTRAIN/QEGTRAIN/Scenes` have their own sources and terms, which this page records for each case that ships. Where something is not confirmed, it says so.

Every case but Waterloo_Surbiton also has one network-wide signalling area (level 0), added by project decision. It is not repeated below.

The rolling stock library of **Add from Library...**, `EGTRAIN/QEGTRAIN/resources/rolling_stock_library.json`, is made from the rolling stock of these cases by `tools/rolling_stock_library.py`, so each unit in it has the source and terms that this page gives for the cases that the library names for it.

## Copenhagen, Milano_Brescia and Paimpol

These three cases come from the dataset *SORTEDMOBILITY: Input data case studies for EGTRAIN rail traffic simulator* on 4TU.ResearchData, by Egidio Quaglietta, Konstantinos Rigos and William Busuttil. The dataset is under CC0 1.0 Universal, which asks for no attribution. The citation at the end is the way to credit it.

### Copenhagen

Source: the Denmark case input, a portion of the Copenhagen suburban network supplied by the infrastructure manager Banedanmark.

Changes for EGTRAIN:

- Two malformed lines of the connections file were repaired.
- Four single-track restrictions were added, at Hellerup (two), Hoje Taastrup and Farum, for the timetable of this case.

### Milano_Brescia

Source: the Italy case input, the line from Pioltello to Rovato supplied by the infrastructure manager RFI.

Changes for EGTRAIN:

- The gradients are divided by 1,000, because the readme of the dataset gives them in per mille. They are stored as rise per length.
- 22 services without a stop are marked as through services.

### Paimpol

Source: the France case input, the single-track line from Guingamp to Paimpol supplied by the infrastructure manager SNCF. Some files differ from the deposit (timetable, train, route and passenger files, among others). They are a later version by the dataset authors, also under CC0 1.0 Universal.

Changes for EGTRAIN: three of the six traction rows of the Draisy train unit are not in the case. The reason is not recorded. Since release 1.2.0 the case runs all eight services of the legacy timetable, four in each direction; earlier releases ran two. The route from Paimpol to Guingamp (`route13`) has the 124 blocks of the legacy route file again; it had started at Tregonneau_Squiffiec. The four single-track restrictions are one block longer at each end, so that they also hold the main-track block under the switch of each loop; with the narrower stretches two trains could meet head to head next to a loop.

## Netherlands

Source: supplied by Egidio Quaglietta, TU Delft, with the original EGTRAIN.

Terms: it may be redistributed with EGTRAIN. No licence name was given, and none is stated here.

Changes for EGTRAIN: the services end at their last stop.

Attribution: none was specified. The original EGTRAIN is credited in **Help > About EGTRAIN**.

## Assignment_Gvc_Gdg_Ut

Source: the geometry is synthetic and was made for EGTRAIN. The four services and their times come from the 2025 TU Delft course model answers. The source of the values of the train unit is not confirmed.

Terms: the geometry and the four services and times may be redistributed. The terms of the train unit values are not confirmed.

Attribution: none specified.

## Amsterdam_Hilversum_Student

Source: the timetable is fictional and was written by the maintainers of EGTRAIN. The network, the stations and the rolling stock are those of the Netherlands case.

Terms: the timetable is released under CC0 1.0 Universal, which asks for no attribution. The network, stations and rolling stock have the terms of the Netherlands case.

Changes for EGTRAIN: only one service, with four runs. The Netherlands background services are left out. See the [student case guide](docs/guides/amsterdam-hilversum-student-case.md).

## Paimpol_closure

Source: the timetable, the timetable variant and the scenarios were written by the maintainers of EGTRAIN. The network, the stations, the rolling stock and the origin-destination matrix of the demand are those of the Paimpol case.

Terms: the timetable, the variant and the scenarios are released under CC0 1.0 Universal, which asks for no attribution. The rest has the terms of the Paimpol case.

Changes for EGTRAIN: an hourly timetable each way from 07:00 to 13:00 replaces the eight services of Paimpol, and the 188 passenger records of Paimpol are left out. The demand of Paimpol, one hour from 07:10:40, is spread over the five hours from 07:00 to 12:00. Two routes for the shuttles, each a part of a route of Paimpol, are added, and the minimum dwell at Tregonneau_Squiffiec is 30 s. The scenario Closure Pontrieaux to Lancerf closes the track between the two stations from 08:10 to 11:00 and switches to shuttles on both sides. See [Run the Paimpol closure case](docs/guides/scenarios.md#run-the-paimpol-closure-case).

## Waterloo_Surbiton

Source: written by the maintainers of EGTRAIN after the case study of Quaglietta et al. (2022), section 5, and the thesis behind it, Spartalis (2021). From these two come the trains (mass, length, traction curve, braking rate and top speed), their order, the departures 50 s apart, the slow start of the first train, the junction at Berrylands, the stations at which the second convoy stops, the coupling thresholds and the margin.

- The distances of the stations are those of the Wikipedia articles on the stations.
- The line speed as far as Wimbledon is that of the SimSig manual for Waterloo, without the 15 mph that it gives for the station throat of Waterloo.
- The block sections, the level track, the line speed from Wimbledon on, the speed over the junction, the dwell times and the planned times are assumptions of the maintainers.

Terms: the paper is open access under CC BY 4.0, which asks for attribution. It gives the length, the top speed and the braking rates of the trains. Their masses, numbers of wagons, jerk, frontal area, resistance coefficient and traction curves, and the length of 93.34 m of the Class 220, come from the thesis alone. The TU Delft repository has no licence information for the thesis, so the terms of these values are not confirmed. The line, its signalling, the timetable and the scenarios are released under CC0 1.0 Universal. [The page on the case](docs/guides/waterloo-surbiton-case.md) lists the sources and the assumptions.

Attribution: the two references below.

- Quaglietta, E., Spartalis, P., Wang, M., Goverde, R. M. P., van Koningsbruggen, P. (2022). Modelling and analysis of Virtual Coupling with dynamic safety margin considering risk factors in railway operations. *Journal of Rail Transport Planning & Management*, 22, 100313. [doi:10.1016/j.jrtpm.2022.100313](https://doi.org/10.1016/j.jrtpm.2022.100313)
- Spartalis, P. (2021). *Capacity benefits of Virtual Coupling over ETCS L3 Moving block in a realistic operational environment*. MSc thesis, Delft University of Technology. [TU Delft repository](https://repository.tudelft.nl/record/uuid:b41f4ac8-a0d1-4697-83e2-5830a3cfeccb)

## Citation

The dataset of Copenhagen, Milano_Brescia and Paimpol:

Quaglietta, E., Rigos, K., Busuttil, W. (2024). *SORTEDMOBILITY: Input data case studies for EGTRAIN rail traffic simulator*, version 1. 4TU.ResearchData. [doi:10.4121/e78d0dc2-3123-4510-a2c5-7ad017a02e33.v1](https://doi.org/10.4121/e78d0dc2-3123-4510-a2c5-7ad017a02e33.v1)
