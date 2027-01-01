export module tk.renderer:config;

export namespace tk::renderer {

constexpr auto Frame_Count                   = 2;
constexpr auto Buffer_Init_Size              = 1024;
constexpr auto Image_Upload_Bytes_Per_Update = 4uz * 1024 * 1024;

}
