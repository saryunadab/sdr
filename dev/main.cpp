#include <SoapySDR/Device.h>
#include <SoapySDR/Formats.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <complex.h>

void bpsk(int *bits, int len, float i_n[], float q_n[]){
    for (int i=0; i<len; i++){
        if (bits[i]==0){
            i_n[i]=-1;
            q_n[i]=0;
        } else{
            i_n[i]=1;
            q_n[i]=0;
        }
    }
}

void upsampling(float i_n[], int len, float q_n[], int sample_rate, float i_u[], float q_u[]){
    for (int i = 0; i < len; i++){
        for (int j = 0; j < sample_rate; j++){
            if (j == 0){
                i_u[i*sample_rate + j] = i_n[i];
                q_u[i*sample_rate + j] = q_n[i];
            } else{
                i_u[i*sample_rate + j] = 0.0f;
                q_u[i*sample_rate + j] = 0.0f;
            }
        }
    }
}

void filter(float i_u[], float q_u[], int len, float i_filt[], float q_filt[]){
    int mask[10] = {1,1,1,1,1,1,1,1,1,1};
    int M = 10;

    for (int n = 0; n < len; n++) {
        float i_sum = 0.0f;
        float q_sum = 0.0f;
        for (int k = 0; k < M; k++) {
            int idx = n - k;
            if (idx >= 0) {
                i_sum += i_u[idx] * mask[k];
                q_sum += q_u[idx] * mask[k];
            }
        }
        i_filt[n] = i_sum;
        q_filt[n] = q_sum;
        printf("I = %f, Q = %f \t", i_filt[n], q_filt[n]);
    }
    printf("\n");
}

int main() {
    int bits[100];
    for (int i=0; i<100; i++){
        bits[i] = rand() % 2;
    }
    int len = sizeof(bits) / sizeof(bits[0]);

    int sample_per_s = 10;
    int upsampled_len = len * sample_per_s;
    float i_n[len];
    float q_n[len];

    bpsk(bits, len, i_n, q_n);

    float i_u[upsampled_len];
    float q_u[upsampled_len];

    upsampling(i_n, len, q_n, sample_per_s, i_u, q_u);

    float i_f[upsampled_len];
    float q_f[upsampled_len];

    filter(i_u, q_u, upsampled_len, i_f, q_f);

    SoapySDRKwargs args = {};
    SoapySDRKwargs_set(&args, "driver", "plutosdr");
    SoapySDRKwargs_set(&args, "uri", "usb:");
    SoapySDRKwargs_set(&args, "direct", "1");
    SoapySDRKwargs_set(&args, "timestamp_every", "1920");
    SoapySDRKwargs_set(&args, "loopback", "0");
    SoapySDRDevice *sdr = SoapySDRDevice_make(&args);
    SoapySDRKwargs_clear(&args);

    int sample_rate = 10e6;
    int carrier_freq = 800e6;

    SoapySDRDevice_setSampleRate(sdr, SOAPY_SDR_RX, 0, sample_rate);
    SoapySDRDevice_setFrequency(sdr, SOAPY_SDR_RX, 0, carrier_freq, NULL);
    SoapySDRDevice_setSampleRate(sdr, SOAPY_SDR_TX, 0, sample_rate);
    SoapySDRDevice_setFrequency(sdr, SOAPY_SDR_TX, 0, carrier_freq, NULL);

    size_t channels[] = {0};
    size_t channel_count = sizeof(channels)/sizeof(channels[0]);

    SoapySDRDevice_setGain(sdr, SOAPY_SDR_RX, 0, 10.0);
    SoapySDRDevice_setGain(sdr, SOAPY_SDR_TX, 0, -90.0);

    SoapySDRStream *rxStream = SoapySDRDevice_setupStream(sdr, SOAPY_SDR_RX, SOAPY_SDR_CS16, channels, channel_count, NULL);
    SoapySDRStream *txStream = SoapySDRDevice_setupStream(sdr, SOAPY_SDR_TX, SOAPY_SDR_CS16, channels, channel_count, NULL);

    SoapySDRDevice_activateStream(sdr, rxStream, 0, 0, 0);
    SoapySDRDevice_activateStream(sdr, txStream, 0, 0, 0);

    size_t rx_mtu = SoapySDRDevice_getStreamMTU(sdr, rxStream);
    size_t tx_mtu = SoapySDRDevice_getStreamMTU(sdr, txStream);

    int16_t tx_buff[2 * tx_mtu];
    int16_t rx_buffer[2 * rx_mtu];

    // Корректное копирование фильтрованных сэмплов в tx_buff без выхода за границы
    int max_samples = (upsampled_len < tx_mtu) ? upsampled_len : tx_mtu;

    for (int i = 0; i < max_samples; i++) {
        tx_buff[2*i] = (int16_t)(i_f[i] * 1600);      // I
        tx_buff[2*i + 1] = (int16_t)(q_f[i] * 1600);  // Q
    }
    // Заполнение оставшихся значений нулями
    for (int i = max_samples; i < (int)tx_mtu; i++) {
        tx_buff[2*i] = 0;
        tx_buff[2*i + 1] = 0;
    }

    // Заполним память для флагов и временных меток (можете подстроить под свои нужды)
    for (size_t i = 0; i < 2; i++) {
        tx_buff[i] = 0xffff;
        tx_buff[10 + i] = 0xffff;
    }

    const long timeoutUs = 400000;
    long long last_time = 0;
    size_t iteration_count = 10;

    FILE *bpsk = fopen("bpsk.pcm", "wb");
    fwrite(tx_buff, sizeof(int16_t), 2 * tx_mtu, bpsk);
    fclose(bpsk);

    FILE *bpsk_p= fopen ("bpsk_p.pcm", "wb");

    for (size_t buffers_read = 0; buffers_read < iteration_count; buffers_read++){
        void *rx_buffs[] = {rx_buffer};
        int flags;
        long long timeNs;

        int sr = SoapySDRDevice_readStream(sdr, rxStream, rx_buffs, rx_mtu, &flags, &timeNs, timeoutUs);

        printf("Buffer: %lu - Samples: %i, Flags: %i, Time: %lli, TimeDiff: %lli\n", buffers_read, sr, flags, timeNs, timeNs - last_time);
        last_time = timeNs;

        long long tx_time = timeNs + (4 * 1000 * 1000); // 4 ms 

        for(size_t i = 0; i < 8; i++){
            uint8_t tx_time_byte = (tx_time >> (i * 8)) & 0xff;
            tx_buff[2 + i] = tx_time_byte << 4;
        }
        fwrite(tx_buff, sizeof(int16_t), 2 * tx_mtu, bpsk_p);
    
        void *tx_buffs[] = {tx_buff};
        if(buffers_read == 2){
            flags = SOAPY_SDR_HAS_TIME;
            int st = SoapySDRDevice_writeStream(sdr, txStream, (const void * const*)tx_buffs, tx_mtu, &flags, tx_time, timeoutUs);
            if ((size_t)st != tx_mtu){
                printf("TX Failed: %i\n", st);
            }
        }
    }
     
    fclose(bpsk_p);

    SoapySDRDevice_deactivateStream(sdr, rxStream, 0, 0);
    SoapySDRDevice_deactivateStream(sdr, txStream, 0, 0);
    SoapySDRDevice_closeStream(sdr, rxStream);
    SoapySDRDevice_closeStream(sdr, txStream);
    SoapySDRDevice_unmake(sdr);

    return 0;
}
