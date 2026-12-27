# Bundled cases

The application packages contain eight bundled cases, and the release pages of the [EGTRAIN website](https://egtrain.samuelbruin.com/) offer them as `.egscene` files. This page lists them with their size.

| Case | Release file | Tracks | Stations | Services | Note |
| --- | --- | ---: | ---: | ---: | --- |
| Netherlands | `Netherlands.egscene` | 268 | 41 | 8 | Every service ends at its last stop: the train leaves the network after its dwell. |
| Paimpol | `Paimpol.egscene` | 6 | 10 | 8 | Paimpol, France. The timetable of the legacy case: four trains each way on a single-track line, which cross at the loops of Tregonneau_Squiffiec, Pontrieaux and Lancerf. Each service runs once. Includes passenger data: 188 passenger records and one hour of demand from 07:10:40, 4,674 passengers over 89 station pairs. A train has 600 places. With the default passenger mass of 75 kg a full one weighs 83 t instead of 38 t, so the busy trains run later than without that mass ([Mass of the passengers](scene-schema.md#mass-of-the-passengers)). |
| Copenhagen | `Copenhagen.egscene` | 168 | 94 | 24 | Copenhagen, Denmark. |
| Milano_Brescia | `Milano_Brescia.egscene` | 38 | 29 | 62 | Milan to Brescia, Italy. The gradients are stored as rise per length; the dataset readme gives them in per mille. |
| Assignment Gvc-Gdg-Ut | `Assignment_Gvc_Gdg_Ut.egscene` | 2 | 3 | 4 | Synthetic two-track fixture. Sources and terms in [Data of the bundled cases](case-data.md). |
| Amsterdam_Hilversum_Student | `Amsterdam_Hilversum_Student.egscene` | 268 | 41 | 1 | Fictional teaching timetable on the Netherlands network, added after release v1.0.2. See the [student case guide](amsterdam-hilversum-student-case.md). |
| Paimpol_closure | `Paimpol_closure.egscene` | 6 | 10 | 6 | Added after release v1.3.1. The Paimpol line with an hourly train each way from 07:00 to 13:00. The one hour of Paimpol demand is spread over 07:00 to 12:00. Its scenario `Closure Pontrieaux to Lancerf` closes the track between the two stations from 08:10 to 11:00 and switches to a timetable of shuttles on both sides. Its passengers have no mass, because its timetable is planned for empty trains. See [Run the Paimpol closure case](scenarios.md#run-the-paimpol-closure-case). |
| Waterloo_Surbiton | `Waterloo_Surbiton.egscene` | 2 | 5 | 8 | Added after release v1.4.0. London Waterloo to Surbiton with two convoys of four trains, after a published case study. Its scenarios run the same trains at ETCS Level 2, at ETCS Level 3 and with virtual coupling. See [Waterloo to Surbiton](waterloo-surbiton-case.md). |

The counts are the numbers of entries in `infrastructure.json` (tracks), `stations.json` (stations) and `services.json` (services), so they can differ from the number of trains in a result window. The case folders are in the folder `Scenes` inside the application packages.

[Data of the bundled cases](case-data.md) gives the source, the changes and the terms of each bundled case.

![The window Speed / distance after a run of Milano_Brescia / baseline, with the speed of six of the 47 trains plotted against the distance in km](../images/case-studies-speed-distance.png)

The Speed / distance result window of Milano_Brescia (baseline) after a run, with six of its 47 trains shown.
