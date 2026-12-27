#!/bin/bash
# All speed measurements, on a computer that does nothing else. Takes about an hour.
# Needs 8.3 GB of free space for the unzipped day (data/day.itch, can be deleted afterwards).
#   bench/all.sh [part ...]      parts: main latency orders groups prices     (all if none is named)
set -eu
cd "$(dirname "$0")/.."
day=data/day.itch gz=data/12302019.NASDAQ_ITCH50.gz
[ -f $day ] || { gunzip -c $gz > $day.part && mv $day.part $day; }
make -s build/bench
for part in ${@:-main latency orders groups prices}; do
  case $part in
    main)    python3 bench/run.py $day results/speed_main.csv 5 parse "book fast" "book standard_library" "book simple"
             python3 bench/run.py $gz results/speed_gz.csv 3 parse "book fast" ;;
    latency) python3 bench/run.py $day results/speed_latency.csv 3 "latency fast" "latency standard_library" \
               "latency fast_growing" "latency standard_library_growing" ;;
    orders)  python3 bench/run.py $day results/speed_orders.csv 3 "book fast" "book orders_standard" "book orders_not_scattered" \
               "book orders_groups_of_1" "book orders_groups_of_4" "book orders_groups_of_16" "book orders_24_bytes" \
               "book orders_pages" "book look_ahead" ;;
    # all sizes with the same code, so that only the size differs; "fast" also uses groups of 8 and must be as fast as that
    groups)  python3 bench/run.py $day results/speed_groups.csv 3 "book fast" "book orders_groups_of_1" "book orders_groups_of_2" \
               "book orders_groups_of_4" "book orders_groups_of_8" "book orders_groups_of_16" ;;
    prices)  python3 bench/run.py $day results/speed_prices.csv 3 "book fast" "book prices_standard" "book prices_only_steps" \
               "book prices_only_binary" "book prices_best_first" ;;
  esac > results/speed_$part.txt
  cat results/speed_$part.txt
done
