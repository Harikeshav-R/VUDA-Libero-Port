#!/bin/bash
#SBATCH --job-name=cigcaps
#SBATCH --time=00:05:00
#SBATCH --gpus-per-node=1
#SBATCH --ntasks=2
#SBATCH --output=%x-%j.out
module load cuda/12.8.1
cd $SLURM_SUBMIT_DIR
nvidia-smi --query-gpu=name,driver_version --format=csv,noheader
gcc -o cigcaps_$SLURM_JOB_ID cigcaps.c -I$CUDA_HOME/include -L$CUDA_HOME/lib64/stubs -lcuda -lvulkan || exit 1
./cigcaps_$SLURM_JOB_ID
rm -f cigcaps_$SLURM_JOB_ID
