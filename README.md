# EGTRAIN

EGTRAIN is a desktop application for microscopic railway simulation. It covers railway networks, signalling, rolling stock, services, timetables, train movement, passenger operations and results in an interactive Qt interface.

[Download](https://egtrain.samuelbruin.com/#download) | [Install](docs/guides/install.md) | [Getting started](docs/guides/getting-started.md) | [Documentation](docs/README.md) | [Report an issue](https://github.com/Ancientkingg/EGTRAIN/issues)

![The main window with a run of Milano_Brescia paused at 06:45:40 at 100x, zoomed in on Treviglio, with trains and their speed labels, the dock Case and Layers with its map key, and Paused in the status bar](docs/images/readme-main-window.png)

A run of Milano_Brescia in the main window, paused with the trains around Treviglio in view.

## What you can do

- Infrastructure and signalling: view tracks, stations, signals and routes in a graphical scene, and give sections a signalling level with signalling areas, including moving block and virtual coupling with a safety margin that can follow the speeds, position errors and delays of the trains.
- Rolling stock, services and timetables: inspect and edit trains, services and timetables, including timetable variants such as the timetable during a line closure.
- Simulation: simulate train movement over signalled infrastructure, including delays and passengers who plan their route, change trains and plan again when a train is full, late or cancelled.
- Disruptions and measures: add signal failures, train breakdowns, track closures and speed restrictions to a scenario, and answer them by cancelling services, turning trains short, holding trains for planned transfer connections, controlling dwell times or switching to a disruption timetable for a time window.
- Case editing and validation: edit cases, validate them before a run, and import legacy cases and railML 2 files.
- Results and exports: review timetable, train-path, passenger load, delay, speed, trajectory, train separation and blocking-time results, compare delays and passenger figures with a baseline run, analyse the phases of a switch to a disruption timetable, follow single passengers in the Passenger Monitor, and export the results as CSV and PNG files.
- Other programs: run cases without the window from the command line, or let another program copy, change, run and compare them through an MCP server ([Use EGTRAIN from other programs](docs/guides/automation.md)).

## Credits and research background

EGTRAIN was originally developed by Dr.ir. [Egidio Quaglietta](https://orcid.org/0000-0002-7936-5832) as a microscopic railway simulation model. Its foundations and early applications are described in his [doctoral thesis](https://doi.org/10.6092/unina/fedoa/8599).

[Samuel Bruin](https://samuelbruin.com/) ([GitHub profile](https://github.com/Ancientkingg)) continues development and maintenance of the desktop application in this repository.

The original EGTRAIN input data for the SORTEDMOBILITY research project are available from [4TU.ResearchData](https://doi.org/10.4121/e78d0dc2-3123-4510-a2c5-7ad017a02e33.v1).

## How to cite

To cite EGTRAIN, use **Cite this repository** in the sidebar of the [GitHub repository](https://github.com/Ancientkingg/EGTRAIN). It is built from [`CITATION.cff`](CITATION.cff).

## Documentation and development

- Install and run a first case: [Installing EGTRAIN](docs/guides/install.md), [Getting started](docs/guides/getting-started.md) and [Common questions](docs/guides/common-questions.md).
- Run a case: [Bundled cases](docs/guides/case-studies.md), [Opening an `.egscene` case](docs/guides/opening-a-case-study.md) and [Command-line options and scene_tool](docs/guides/command-line.md).
- Create or edit cases: [Editing and validating a case](docs/guides/editing-a-case.md) and the [V1 scene schema reference](docs/guides/scene-schema.md).
- Build the application from source: [Getting started as a developer](docs/development/getting-started.md).
- Build, test and contribute: [Build from source](docs/development/build.md), [Testing](docs/development/testing.md), [Coding guidelines](docs/development/coding-guidelines.md), [V1 Scene Model](docs/architecture/scene-model.md) and, for the repository layout, [QEGTRAIN source layout](docs/architecture/source-layout.md#top-level-layout).

EGTRAIN is a C++17 application built with Qt 6 and CMake. See [Documentation](docs/README.md) for the full list.

## Support

Report problems in [GitHub Issues](https://github.com/Ancientkingg/EGTRAIN/issues). Please include the application version, your operating system, the steps to reproduce the problem, and what you expected against what happened. [What should I attach to a bug report?](docs/guides/common-questions.md#what-should-i-attach-to-a-bug-report) says where to find each of them.

Do not upload private project data, such as case files, logs or screenshots with data you do not want to share, unless it is needed to explain the problem. Remove what you do not want to share.

## License

EGTRAIN's source code is licensed under the
[GNU General Public License, version 3 only](LICENSE)
(`GPL-3.0-only`).

Third-party components retain their own licenses, which
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) lists for the libraries in the release packages. The code license does not
cover the datasets of the bundled cases or grant rights to third-party assets; their
respective terms and permissions apply. The terms of each bundled case are in
[DATA.md](DATA.md).
