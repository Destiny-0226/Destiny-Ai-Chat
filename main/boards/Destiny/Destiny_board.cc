#include "wifi_board.h"
#include "display/lcd_display.h"
#include "system_reset.h"
#include "application.h"

#include "button.h"
#include "config.h"
#include "led/circular_strip.h"
#include "esp32_camera.h"
#include "codecs/es8311_audio_codec.h"

#include <wifi_station.h>
#include <esp_log.h>
#include <driver/i2c_master.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <driver/spi_common.h>

#define TAG "Destiny"

LV_FONT_DECLARE(font_puhui_16_4);
LV_FONT_DECLARE(font_awesome_16_4);

typedef enum
{
    ADC_BUTTON_FRONT,
    ADC_BUTTON_BACK,
    ADC_BUTTON_NUM
} adc_button_t;

class Destiny : public WifiBoard
{
private:
    Button boot_button_ = nullptr;
    Button *adc_button_[ADC_BUTTON_NUM] = {nullptr};
    i2c_master_bus_handle_t i2c_bus_ = nullptr;
    LcdDisplay *display_ = nullptr;
    Esp32Camera *camera_ = nullptr;

    void InitializeI2c()
    {
        i2c_master_bus_config_t i2c_bus_cfg = {
            .i2c_port = I2C_NUM_0,
            .sda_io_num = AUDIO_I2C_SDA_PIN,
            .scl_io_num = AUDIO_I2C_SCL_PIN,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .intr_priority = 0,
            .trans_queue_depth = 0,
            .flags = {
                .enable_internal_pullup = 1,
            },
        };
        ESP_ERROR_CHECK(i2c_new_master_bus(&i2c_bus_cfg, &i2c_bus_));
    }

    void InitializeSpi()
    {
        spi_bus_config_t buscfg = {
            .mosi_io_num = DISPLAY_MOSI_PIN,
            .miso_io_num = DISPLAY_MISO_PIN,
            .sclk_io_num = DISPLAY_CLK_PIN,
            .quadwp_io_num = GPIO_NUM_NC,
            .quadhd_io_num = GPIO_NUM_NC,
            .max_transfer_sz = DISPLAY_WIDTH * DISPLAY_HEIGHT * sizeof(uint16_t),
        };
        ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));
    }

    void InitializeButtons()
    {

        button_config_t button_settings = {
            .long_press_time = 2000,
            .short_press_time = 75,
        };

        button_adc_config_t front_button_cfg = {
            .unit_id = ADC_UNIT_1,
            .adc_channel = ADC_CHANNEL_7,
            .button_index = 0,
            .min = 0,
            .max = 100,
        };

        button_adc_config_t back_button_cfg = {

            .unit_id = ADC_UNIT_1,
            .adc_channel = ADC_CHANNEL_7,
            .button_index = 1,
            .min = 1000,
            .max = 2000,
        };

        adc_button_[0] = new AdcButton(front_button_cfg, button_settings);
        adc_button_[1] = new AdcButton(back_button_cfg, button_settings);

        adc_button_[ADC_BUTTON_FRONT]->OnClick([this]()
                                               {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting && !WifiStation::GetInstance().IsConnected()) {
            ResetWifiConfiguration();
        }
        app.ToggleChatState(); });

        adc_button_[ADC_BUTTON_BACK]->OnLongPress([this]()
                                                  {
            ResetWifiConfiguration(); 
        ESP_LOGI(TAG, "Back Button LongPress"); });
    }

    void InitializeLcdDisplay()
    {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;
        // 液晶屏控制IO初始化
        ESP_LOGD(TAG, "Install panel IO");
        esp_lcd_panel_io_spi_config_t io_config = {
            .cs_gpio_num = DISPLAY_CS_PIN,
            .dc_gpio_num = DISPLAY_DC_PIN,
            .spi_mode = DISPLAY_SPI_MODE,
            .pclk_hz = SPI_MASTER_FREQ_40M,
            .trans_queue_depth = 10,
            .lcd_cmd_bits = 8,
            .lcd_param_bits = 8,
        };
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_config, &panel_io));

        // 初始化液晶屏驱动芯片
        ESP_LOGD(TAG, "Install LCD driver");
        esp_lcd_panel_dev_config_t panel_config = {
            .reset_gpio_num = DISPLAY_RST_PIN,
            .rgb_ele_order = DISPLAY_RGB_ORDER,
            .bits_per_pixel = 16,
        };
        ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(panel_io, &panel_config, &panel));

        esp_lcd_panel_reset(panel);
        esp_lcd_panel_init(panel);
        esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR);
        esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
        esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);

        display_ = new SpiLcdDisplay(panel_io, panel,
                                     DISPLAY_WIDTH, DISPLAY_HEIGHT, DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY,
                                     {
                                         .text_font = &font_puhui_16_4,
                                         .icon_font = &font_awesome_16_4,
#if CONFIG_USE_WECHAT_MESSAGE_STYLE
                                         .emoji_font = font_emoji_32_init(),
#else
                                         .emoji_font = DISPLAY_HEIGHT >= 240 ? font_emoji_64_init() : font_emoji_32_init(),
#endif
                                     });
    }

    void InitializeCamera()
    {
        camera_config_t camera_cfg = {};
        camera_cfg.pin_pwdn = CAM_PWDN_PIN;
        camera_cfg.pin_reset = CAM_RESET_PIN;
        camera_cfg.pin_xclk = CAM_XCLK_PIN;
        camera_cfg.pin_sccb_sda = -1; // -1 表示已经初始化
        camera_cfg.pin_sccb_scl = CAM_I2C_SCL_PIN;
        camera_cfg.sccb_i2c_port = CAM_I2C_PORT;
        camera_cfg.pin_d7 = CAM_D7_PIN;
        camera_cfg.pin_d6 = CAM_D6_PIN;
        camera_cfg.pin_d5 = CAM_D5_PIN;
        camera_cfg.pin_d4 = CAM_D4_PIN;
        camera_cfg.pin_d3 = CAM_D3_PIN;
        camera_cfg.pin_d2 = CAM_D2_PIN;
        camera_cfg.pin_d1 = CAM_D1_PIN;
        camera_cfg.pin_d0 = CAM_D0_PIN;
        camera_cfg.pin_vsync = CAM_VSYNC_PIN;
        camera_cfg.pin_href = CAM_HREF_PIN;
        camera_cfg.pin_pclk = CAM_PCLK_PIN;
        camera_cfg.xclk_freq_hz = XCLK_FREQ_HZ;
        // camera_cfg.ledc_timer = LEDC_TIMER_0; // S3 不需要
        // camera_cfg.ledc_channel = LEDC_CHANNEL_0; // S3 不需要
        camera_cfg.pixel_format = PIXFORMAT_RGB565;
        camera_cfg.frame_size = FRAMESIZE_QVGA;
        camera_cfg.jpeg_quality = 12;
        camera_cfg.fb_count = 1;
        camera_cfg.fb_location = CAMERA_FB_IN_PSRAM;
        camera_cfg.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
        camera_ = new Esp32Camera(camera_cfg);
        camera_->SetHMirror(false);
    }

public:
    Destiny() : boot_button_(BOOT_BUTTON_PIN)
    {
        ESP_LOGI(TAG, "Initializing Destiny");
        InitializeI2c();
        InitializeSpi();
        InitializeLcdDisplay();
        InitializeButtons();
        InitializeCamera();
        if (DISPLAY_BACKLIGHT_PIN != GPIO_NUM_NC)
        {
            GetBacklight()->RestoreBrightness();
        }
    }

    virtual AudioCodec *GetAudioCodec() override
    {
        static Es8311AudioCodec audio_codec_(
            i2c_bus_,
            AUDIO_I2C_PORT,
            AUDIO_INPUT_SAMPLE_RATE,
            AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_MCLK_PIN,
            AUDIO_I2S_BCLK_PIN,
            AUDIO_I2S_WS_PIN,
            AUDIO_I2S_DOUT_PIN,
            AUDIO_I2S_DIN_PIN,
            AUDIO_PA_PIN,
            AUDIO_ES8311_ADDR,
            false);
        return &audio_codec_;
    }

    virtual Led *GetLed() override
    {
        static CircularStrip led(LED_STRIP_PIN, 2);
        return &led;
    }

    virtual Display *GetDisplay() override
    {
        return display_;
    }

    virtual Backlight *GetBacklight() override
    {
        if (DISPLAY_BACKLIGHT_PIN != GPIO_NUM_NC)
        {
            static PwmBacklight backlight(DISPLAY_BACKLIGHT_PIN, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
            return &backlight;
        }
        return nullptr;
    }

    virtual Camera *GetCamera() override
    {
        return camera_;
    }
};

// test

DECLARE_BOARD(Destiny);
