#!/bin/bash
#SBATCH --job-name=vkcaps
#SBATCH --time=00:05:00
#SBATCH --gpus-per-node=1
#SBATCH --ntasks=2
#SBATCH --output=%x-%j.out
cd $SLURM_SUBMIT_DIR
nvidia-smi --query-gpu=name,driver_version --format=csv,noheader
gcc -o vkcaps_$SLURM_JOB_ID vkcaps.c -lvulkan || exit 1
./vkcaps_$SLURM_JOB_ID
rm -f vkcaps_$SLURM_JOB_ID
