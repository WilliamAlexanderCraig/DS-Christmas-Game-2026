Level files made in the web editor (https://williamalexandercraig.github.io/DS-Christmas-Game-2026/editor/) go here as *.json.
The build bakes every file in this folder into source/levels_data.c (scripts/bake_levels.py runs by itself from make; you can also run it by
hand). The game's boot menu then lists them under START, in file-name order, up to 8. A bad level stops the build and names the file and
the problem.
