// Builds os24arm (OS/2 Warp 4.52 for ARM64):
//   - the QEMU-target kernel image (os2warp.img) and an ISO holding it
//     (os2warp-arm64.iso; not bootable, there's no EFI loader)
//   - the Raspberry Pi 3+ kernel image (kernel8.img)
//   - the BeagleBone Black (os2warp-bbb.img) and BeagleV-Ahead
//     (os2warp-beaglev-ahead.img) kernel images, each with its uEnv.txt
//   - the QEMU RISC-V kernel image (os2warp-qemu-riscv.img)
//
// The agent needs clang, lld, llvm-{objcopy,nm,ar,ranlib}, cmake and
// xorriso (docs/building.md); on Debian/Ubuntu the first stage installs
// them with ci/scripts/install-deps-linux.sh.
pipeline {
    agent any

    options {
        timestamps()
        disableConcurrentBuilds()
    }

    environment {
        // install-deps-linux.sh installs clang-17 with no plain "clang";
        // other agents need "clang" on PATH.
        CC = "${fileExists('/etc/debian_version') ? 'clang-17' : 'clang'}"
    }

    stages {
        stage('Install dependencies') {
            when { expression { isUnix() && fileExists('/etc/debian_version') } }
            steps {
                sh 'ci/scripts/install-deps-linux.sh'
            }
        }

        stage('Build QEMU image + ISO') {
            steps {
                sh 'ci/scripts/build-qemu.sh build'
            }
        }

        stage('Build Raspberry Pi 3+ image') {
            steps {
                sh 'ci/scripts/build-rpi.sh build-rpi'
                // The flashable card image too (FAT boot + ext4 partition);
                // the QEMU boot smoke for it runs in the GitHub workflow.
                sh 'cmake --build build-rpi --target sdcard'
            }
        }

        stage('Build BeagleBone Black image') {
            steps {
                sh 'ci/scripts/build-beagle.sh BBB build-bbb'
            }
        }

        stage('Build BeagleV-Ahead image') {
            steps {
                sh 'ci/scripts/build-beagle.sh BEAGLEV_AHEAD build-beaglev-ahead'
            }
        }

        stage('Build QEMU RISC-V image') {
            steps {
                sh 'ci/scripts/build-beagle.sh QEMU_RISCV build-qemu-riscv'
            }
        }
    }

    post {
        success {
            archiveArtifacts artifacts: 'build/os2warp.img,build/os2warp-arm64.iso,build-rpi/kernel8.img,build-rpi/os2warp-rpi3.img,build-bbb/os2warp-bbb.img,build-bbb/uEnv.txt,build-beaglev-ahead/os2warp-beaglev-ahead.img,build-beaglev-ahead/uEnv.txt,build-qemu-riscv/os2warp-qemu-riscv.img', fingerprint: true
        }
        always {
            cleanWs()
        }
    }
}
